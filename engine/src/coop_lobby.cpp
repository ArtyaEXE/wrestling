#include "coop_lobby.h"
#include "coop.h"
#include "front_menu.h"
#include "renderer.h"
#include "video/screen.h"
#include <SDL.h>
#include <algorithm>
#include <fstream>
#include <filesystem>

namespace wwf {
std::string coop_relay_endpoint(const char *executable)
{
    std::ifstream file(std::filesystem::path(executable).parent_path() / "coop-relay.txt");
    std::string endpoint;
    file >> endpoint;
    return endpoint;
}
uint64_t coop_signature(const char *executable, uint64_t hash)
{
    std::ifstream file(executable, std::ios::binary);
    char chunk[32768];
    while (file) {
        file.read(chunk, sizeof(chunk));
        for (std::streamsize i=0; i<file.gcount(); ++i)
            hash = (hash ^ static_cast<unsigned char>(chunk[i])) * 1099511628211ull;
    }
    return file.eof() ? hash : 0;
}

LobbyResult enter_lobby(CoopLink &link, FrontMenu &menu, Renderer &renderer, const std::function<void()> &pump_audio)
{
    using State = CoopLink::State;
    bool editing = false, copied = false;
    bool invite_menu = !link.partner_available();
    std::string invite;
    int focus = 0;
    auto paste = [&](const char *chars) {
        if (!chars) return;
        for (; *chars && invite.size() < 22; ++chars)
            if ((*chars >= '0' && *chars <= '9') || *chars == '.' || *chars == ':') invite += *chars;
    };
    FramePixels last_lobby{};
    auto leave = [&](LobbyResult result) {
        SDL_StopTextInput();
        if (result == LobbyResult::back && last_lobby.data &&
            !renderer.cover_for_handoff(last_lobby, menu.door_art(), pump_audio)) return LobbyResult::quit;
        if (result == LobbyResult::play && last_lobby.data)
            renderer.start_screen_change(last_lobby, menu.door_art());
        return result;
    };
    for (;;) {
        renderer.poll_display_trial();
        link.poll();
        const auto state = link.state();
        if (state == State::playing) return leave(LobbyResult::play);
        std::string status, detail;
        std::vector<std::string> actions;
        if (state == State::idle && !invite_menu) {
            status = "TWO PLAYERS VS CPU"; actions = {"PLAY WITH PARTNER", "PLAY BY INVITE", "BACK"};
        } else if (state == State::idle && !editing) {
            status = "TWO PLAYERS VS CPU"; actions = {"HOST LOBBY", "JOIN LOBBY", "BACK"};
        } else if (state == State::idle) {
            status = "TYPE OR PASTE INVITE"; detail = invite; actions = {"CONNECT", "BACK"};
        } else if (state == State::ended) {
            status = link.message(); actions = {"BACK"};
        } else if (state == State::syncing) {
            status = "SYNCING MATCH"; actions = {"BACK"};
        } else if (link.pairing()) {
            status = state == State::waiting ? "WAITING FOR PARTNER" : "CONNECTING TO PARTNER";
            actions = {"BACK"};
        } else if (link.hosting() && state == State::connecting) {
            status = "CREATING ROOM"; actions = {"BACK"};
        } else if (link.hosting()) {
            status = state == State::ready ? "GUEST READY" : "WAITING FOR GUEST";
            detail = link.invite();
            if (state == State::ready) actions.push_back("START MATCH");
            actions.push_back(copied ? "INVITE COPIED" : "COPY INVITE");
            actions.push_back("BACK");
        } else {
            status = state == State::ready ? "WAITING FOR HOST" : "CONNECTING";
            actions = {"BACK"};
        }
        focus = std::clamp(focus, 0, static_cast<int>(actions.size())-1);
        if (renderer.frame_view() == wwf::FrameView::Wide) {
            last_lobby = {menu.lobby_picture_wide(status, detail, actions, focus), video::kWideW, kScreenH};
        } else {
            last_lobby = {menu.lobby_picture(status, detail, actions, focus), kScreenW, kScreenH};
        }
        renderer.present(last_lobby.data, last_lobby.width, last_lobby.height);
        pump_audio();
        SDL_Event event;
        if (!SDL_WaitEventTimeout(&event, 8)) continue;
        if (event.type == SDL_QUIT) return leave(LobbyResult::quit);
        if (event.type == SDL_RENDER_DEVICE_RESET || event.type == SDL_RENDER_TARGETS_RESET)
            renderer.reset_video_textures();
        if (menu.pads()) menu.pads()->handle(event);  // a gamepad connected or gone
        if (renderer.changing_screen()) continue;
        if (event.type == SDL_TEXTINPUT && editing) paste(event.text.text);
        bool choose = false;
        if (event.type == SDL_CONTROLLERBUTTONDOWN) {  // the pad: d-pad moves, bottom button / Start picks, right / Back leaves
            const int count = static_cast<int>(actions.size());
            switch (event.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: focus = (focus + 1) % count; break;
            case SDL_CONTROLLER_BUTTON_DPAD_UP: focus = (focus + count - 1) % count; break;
            case SDL_CONTROLLER_BUTTON_A:
            case SDL_CONTROLLER_BUTTON_START: choose = true; break;
            case SDL_CONTROLLER_BUTTON_B:
            case SDL_CONTROLLER_BUTTON_BACK: return leave(LobbyResult::back);
            default: break;
            }
        }
        if (event.type == SDL_MOUSEMOTION || (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT)) {
            const bool click = event.type == SDL_MOUSEBUTTONDOWN;
            int x = -1, y = -1;  // the window position in game pixels (-1: outside the picture)
            if (!renderer.to_game(click ? event.button.x : event.motion.x, click ? event.button.y : event.motion.y, x, y))
                x = y = -1;
            if (renderer.presented_wide()) x -= wwf::video::kWideLeft;  // the lobby is drawn on the classic canvas
            const int row = (y-148)/32;
            if (x >= 65 && x <= 335 && y >= 148 && row < static_cast<int>(actions.size())) {
                focus = row; choose = click;
            }
        }
        if (event.type == SDL_KEYDOWN && !event.key.repeat) {
            const auto key = event.key.keysym.sym;
            if (key == SDLK_ESCAPE) return leave(LobbyResult::back);
            if (editing && key == SDLK_BACKSPACE && !invite.empty()) invite.pop_back();
            if (editing && key == SDLK_v && (event.key.keysym.mod & KMOD_CTRL)) {
                char *value = SDL_GetClipboardText(); invite.clear(); paste(value); SDL_free(value);
            }
            const int count = static_cast<int>(actions.size());
            auto bound = [&](KeyboardBindings::Action action) {
                const int scan = event.key.keysym.scancode;
                return scan == menu.bindings().key(0, action) || scan == menu.bindings().key(1, action);
            };
            if (editing ? key == SDLK_DOWN : bound(KeyboardBindings::Down)) focus = (focus+1)%count;
            if (editing ? key == SDLK_UP : bound(KeyboardBindings::Up)) focus = (focus+count-1)%count;
            choose = editing ? (key == SDLK_RETURN || key == SDLK_KP_ENTER)
                             : (bound(KeyboardBindings::Start) || bound(KeyboardBindings::Punch));
        }
        if (!choose) continue;
        const auto &action = actions[focus];
        if (action == "BACK") {
            if (state == State::idle && editing) { SDL_StopTextInput(); editing = false; }
            else if (state == State::idle && invite_menu && link.partner_available()) invite_menu = false;
            else return leave(LobbyResult::back);
            focus = 0;
            continue;
        }
        if (action == "HOST LOBBY" || action == "JOIN LOBBY" || action == "CONNECT" || action == "PLAY WITH PARTNER")
            renderer.start_screen_change(last_lobby, menu.door_art());
        if (action == "PLAY WITH PARTNER") link.play_with_partner();
        else if (action == "PLAY BY INVITE") invite_menu = true;
        else if (action == "HOST LOBBY") link.host();
        else if (action == "JOIN LOBBY") { editing = true; SDL_StartTextInput(); }
        else if (action == "CONNECT") { editing = false; SDL_StopTextInput(); link.join(invite); }
        else if (action == "START MATCH") link.start();
        else copied = SDL_SetClipboardText(link.invite().c_str()) == 0;
        focus = 0;
    }
}
}

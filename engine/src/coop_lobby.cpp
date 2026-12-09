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
    enum class Page { start, invite, enter_invite, pair, enter_pair };
    Page page = link.relay_available() ? Page::start : Page::invite;
    bool copied = false;
    std::string input, pair_status;
    int focus = 0;
    auto paste = [&](const char *chars) {
        if (!chars) return;
        const bool pairing = page == Page::enter_pair;
        const size_t limit = pairing ? 25 : 22;
        for (; *chars && input.size() < limit; ++chars) {
            const char c = *chars;
            if (c >= '0' && c <= '9') input += c;
            else if (pairing && c >= 'a' && c <= 'f') input += char(c - 'a' + 'A');
            else if (pairing ? c >= 'A' && c <= 'F' : c == '.' || c == ':') input += c;
        }
        if (pairing) pair_status.clear();
    };
    auto set_page = [&](Page next) {
        page = next;
        input.clear();
        pair_status.clear();
        focus = 0;
        if (next == Page::enter_invite || next == Page::enter_pair) SDL_StartTextInput();
        else SDL_StopTextInput();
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
        const bool editing = page == Page::enter_invite || page == Page::enter_pair;
        std::string status, detail;
        std::vector<std::string> actions;
        if (state == State::idle && page == Page::start) {
            status = "TWO PLAYERS VS CPU";
            actions = {"PLAY WITH PARTNER", "PLAY BY INVITE", "PARTNER SETUP", "BACK"};
        } else if (state == State::idle && page == Page::invite) {
            status = "TWO PLAYERS VS CPU"; actions = {"HOST LOBBY", "JOIN LOBBY", "BACK"};
        } else if (state == State::idle && page == Page::pair) {
            status = link.partner_available() ? "PARTNER CONFIGURED" : "SET UP A PRIVATE PAIR";
            detail = pair_status;
            actions = {"CREATE PAIR CODE", "ENTER PAIR CODE"};
            if (link.partner_available()) actions.push_back("COPY PAIR CODE");
            actions.push_back("BACK");
        } else if (state == State::idle && page == Page::enter_pair) {
            status = pair_status.empty() ? "TYPE OR PASTE PAIR CODE" : pair_status;
            detail = input;
            actions = {"SAVE PAIR", "BACK"};
        } else if (state == State::idle) {
            status = link.relay_available() ? "TYPE OR PASTE INVITE CODE" : "TYPE OR PASTE LAN INVITE";
            detail = input;
            actions = {"CONNECT", "BACK"};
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
        bool choose = false, back = false;
        if (event.type == SDL_CONTROLLERBUTTONDOWN) {  // the pad: d-pad moves, bottom button / Start picks, right / Back leaves
            const int count = static_cast<int>(actions.size());
            switch (event.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: focus = (focus + 1) % count; break;
            case SDL_CONTROLLER_BUTTON_DPAD_UP: focus = (focus + count - 1) % count; break;
            case SDL_CONTROLLER_BUTTON_A:
            case SDL_CONTROLLER_BUTTON_START: choose = true; break;
            case SDL_CONTROLLER_BUTTON_B:
            case SDL_CONTROLLER_BUTTON_BACK: back = true; break;
            default: break;
            }
        }
        if (event.type == SDL_MOUSEMOTION || (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT)) {
            const bool click = event.type == SDL_MOUSEBUTTONDOWN;
            int x = -1, y = -1;  // the window position in game pixels (-1: outside the picture)
            if (!renderer.to_game(click ? event.button.x : event.motion.x, click ? event.button.y : event.motion.y, x, y))
                x = y = -1;
            if (renderer.presented_wide()) x -= wwf::video::kWideLeft;  // the lobby is drawn on the classic canvas
            const int count = static_cast<int>(actions.size());
            if (x >= 65 && x <= 335) {
                for (int row = 0; row < count; ++row) {
                    const int middle = lobby_action_y(row, count);
                    const int half = count > 3 ? 12 : 16;
                    if (y >= middle - half && y < middle + half) {
                        focus = row; choose = click; break;
                    }
                }
            }
        }
        if (event.type == SDL_KEYDOWN && !event.key.repeat) {
            const auto key = event.key.keysym.sym;
            if (key == SDLK_ESCAPE) back = true;
            if (editing && key == SDLK_BACKSPACE && !input.empty()) { input.pop_back(); pair_status.clear(); }
            if (editing && key == SDLK_v && (event.key.keysym.mod & KMOD_CTRL)) {
                char *value = SDL_GetClipboardText(); input.clear(); paste(value); SDL_free(value);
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
        if (!choose && !back) continue;
        const auto &action = actions[focus];
        if (back || action == "BACK") {
            if (state == State::idle && page == Page::enter_pair) set_page(Page::pair);
            else if (state == State::idle && page == Page::enter_invite) set_page(Page::invite);
            else if (state == State::idle && (page == Page::pair || (page == Page::invite && link.relay_available())))
                set_page(Page::start);
            else return leave(LobbyResult::back);
            continue;
        }
        if (action == "HOST LOBBY" || action == "JOIN LOBBY" || action == "CONNECT" ||
            (action == "PLAY WITH PARTNER" && link.partner_available()))
            renderer.start_screen_change(last_lobby, menu.door_art());
        if (action == "PLAY WITH PARTNER") {
            if (link.partner_available()) link.play_with_partner();
            else set_page(Page::pair);
        } else if (action == "PARTNER SETUP") set_page(Page::pair);
        else if (action == "CREATE PAIR CODE") {
            pair_status = link.create_partner() ? "SHARE THIS CODE VIA COPY" : "COULD NOT SAVE PAIR";
        } else if (action == "COPY PAIR CODE") {
            pair_status = SDL_SetClipboardText(link.partner_code().c_str()) == 0 ? "PAIR CODE COPIED" : "COPY FAILED";
        } else if (action == "ENTER PAIR CODE") set_page(Page::enter_pair);
        else if (action == "SAVE PAIR") {
            switch (link.save_partner(input)) {
            case CoopLink::PairSettings::saved: set_page(Page::pair); pair_status = "PAIR SAVED"; break;
            case CoopLink::PairSettings::invalid_code: pair_status = "INVALID PAIR CODE"; break;
            case CoopLink::PairSettings::write_failed: pair_status = "COULD NOT SAVE PAIR"; break;
            }
        } else if (action == "PLAY BY INVITE") set_page(Page::invite);
        else if (action == "HOST LOBBY") link.host();
        else if (action == "JOIN LOBBY") set_page(Page::enter_invite);
        else if (action == "CONNECT") {
            auto invite = std::move(input);
            set_page(Page::invite);
            link.join(invite);
        }
        else if (action == "START MATCH") link.start();
        else if (action == "COPY INVITE" || action == "INVITE COPIED") copied = SDL_SetClipboardText(link.invite().c_str()) == 0;
        if (!editing) focus = 0;
    }
}
}

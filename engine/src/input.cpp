#include "input.h"

#include <SDL.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace wwf {

namespace {

using KB = KeyboardBindings;
constexpr uint16_t buttons[KB::Count] = {BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_PUNCH | BTN_KICK,
    BTN_START, BTN_PUNCH, BTN_SUPER_PUNCH, BTN_KICK, BTN_SUPER_KICK, BTN_BLOCK};
constexpr const char *actions[KB::Count] = {"UP", "DOWN", "LEFT", "RIGHT", "RUN", "START",
    "PUNCH", "SUPER PUNCH", "KICK", "SUPER KICK", "BLOCK"};

} // namespace

// The pad's default layout, by position (Xbox labels): directions on the d-pad and stick; X punch, Y super punch,
// A kick, B super kick (the arcade's two rows), RB block, LB run, Start.
constexpr std::array<int, KB::Count> kDefaultPad = {
    kPadNone, kPadNone, kPadNone, kPadNone, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_START,
    SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
    SDL_CONTROLLER_BUTTON_RIGHTSHOULDER};
constexpr int kStickThreshold = 16384, kTriggerThreshold = 16384;

KeyboardBindings::KeyboardBindings() : keys_{{
    {SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D, SDL_SCANCODE_H, SDL_SCANCODE_RETURN,
     SDL_SCANCODE_G, SDL_SCANCODE_J, SDL_SCANCODE_V, SDL_SCANCODE_N, SDL_SCANCODE_B},
    {SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_ENTER,
     SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_9, SDL_SCANCODE_KP_8}
}}, pads_{{kDefaultPad, kDefaultPad}} {}

const char *KeyboardBindings::action_name(Action action) { return actions[action]; }

std::string KeyboardBindings::key_name(int scan)
{
    if (scan >= SDL_SCANCODE_A && scan <= SDL_SCANCODE_Z) return std::string(1, char('A' + scan - SDL_SCANCODE_A));
    if (scan >= SDL_SCANCODE_1 && scan <= SDL_SCANCODE_0 && scan != SDL_SCANCODE_5 && scan != SDL_SCANCODE_6)
        return std::to_string((scan - SDL_SCANCODE_1 + 1) % 10);
    if (scan >= SDL_SCANCODE_KP_1 && scan <= SDL_SCANCODE_KP_0)
        return "NUM " + std::to_string((scan - SDL_SCANCODE_KP_1 + 1) % 10);
    switch (scan) {
    case SDL_SCANCODE_RETURN: return "ENTER";
    case SDL_SCANCODE_KP_ENTER: return "NUM ENTER";
    case SDL_SCANCODE_UP: return "UP";
    case SDL_SCANCODE_DOWN: return "DOWN";
    case SDL_SCANCODE_LEFT: return "LEFT";
    case SDL_SCANCODE_RIGHT: return "RIGHT";
    case SDL_SCANCODE_SPACE: return "SPACE";
    case SDL_SCANCODE_BACKSPACE: return "BACKSPACE";
    case SDL_SCANCODE_LSHIFT: return "L SHIFT";
    case SDL_SCANCODE_RSHIFT: return "R SHIFT";
    case SDL_SCANCODE_LCTRL: return "L CTRL";
    case SDL_SCANCODE_RCTRL: return "R CTRL";
    case SDL_SCANCODE_LALT: return "L ALT";
    case SDL_SCANCODE_RALT: return "R ALT";
    case SDL_SCANCODE_INSERT: return "INSERT";
    case SDL_SCANCODE_DELETE: return "DELETE";
    case SDL_SCANCODE_HOME: return "HOME";
    case SDL_SCANCODE_END: return "END";
    case SDL_SCANCODE_PAGEUP: return "PAGE UP";
    case SDL_SCANCODE_PAGEDOWN: return "PAGE DOWN";
    case SDL_SCANCODE_COMMA: return "COMMA";
    case SDL_SCANCODE_PERIOD: return "PERIOD";
    case SDL_SCANCODE_SLASH: return "SLASH";
    case SDL_SCANCODE_BACKSLASH: return "BACKSLASH";
    case SDL_SCANCODE_LEFTBRACKET: return "L BRACKET";
    case SDL_SCANCODE_RIGHTBRACKET: return "R BRACKET";
    case SDL_SCANCODE_SEMICOLON: return "SEMICOLON";
    case SDL_SCANCODE_APOSTROPHE: return "QUOTE";
    case SDL_SCANCODE_GRAVE: return "GRAVE";
    case SDL_SCANCODE_KP_PLUS: return "NUM PLUS";
    case SDL_SCANCODE_KP_MINUS: return "NUM MINUS";
    case SDL_SCANCODE_KP_DIVIDE: return "NUM DIVIDE";
    case SDL_SCANCODE_KP_MULTIPLY: return "NUM TIMES";
    case SDL_SCANCODE_KP_PERIOD: return "NUM DOT";
    case SDL_SCANCODE_F1: return "F1";
    case SDL_SCANCODE_F4: return "F4";
    case SDL_SCANCODE_F5: return "F5";
    case SDL_SCANCODE_F12: return "F12";
    default: return {};
    }
}

std::string KeyboardBindings::pad_name(int input, int family)
{
    if (input == kPadNone) return "NONE";
    const bool ps = family == PadPlayStation, nin = family == PadNintendo;
    switch (input) {
    case SDL_CONTROLLER_BUTTON_A: return ps ? "CROSS" : nin ? "B" : "A";       // by position: bottom
    case SDL_CONTROLLER_BUTTON_B: return ps ? "CIRCLE" : nin ? "A" : "B";      // right
    case SDL_CONTROLLER_BUTTON_X: return ps ? "SQUARE" : nin ? "Y" : "X";      // left
    case SDL_CONTROLLER_BUTTON_Y: return ps ? "TRIANGLE" : nin ? "X" : "Y";    // top
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return ps ? "L1" : nin ? "L" : "LB";
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return ps ? "R1" : nin ? "R" : "RB";
    case kPadLeftTrigger: return ps ? "L2" : nin ? "ZL" : "LT";
    case kPadRightTrigger: return ps ? "R2" : nin ? "ZR" : "RT";
    case SDL_CONTROLLER_BUTTON_LEFTSTICK: return ps ? "L3" : "L STICK";
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return ps ? "R3" : "R STICK";
    case SDL_CONTROLLER_BUTTON_START: return ps ? "OPTIONS" : nin ? "PLUS" : "START";
    case SDL_CONTROLLER_BUTTON_PADDLE1: return "PADDLE 1";
    case SDL_CONTROLLER_BUTTON_PADDLE2: return "PADDLE 2";
    case SDL_CONTROLLER_BUTTON_PADDLE3: return "PADDLE 3";
    case SDL_CONTROLLER_BUTTON_PADDLE4: return "PADDLE 4";
    default: return {};  // the d-pad (directions), Back (pause), Guide: not bindable
    }
}

// A key in use (by any action of either player) is taken from there: that action is left without one.
const char *KeyboardBindings::assign(int player, Action action, int scan, std::string *moved)
{
    if (key_name(scan).empty()) return "KEY UNAVAILABLE";
    if (keys_[player][action] == scan) return nullptr;
    for (int p = 0; p < 2; ++p)
        for (int a = 0; a < Count; ++a)
            if (keys_[p][a] == scan) {
                keys_[p][a] = 0;
                if (moved) *moved = std::string(p != player ? (p ? "P2 " : "P1 ") : "") + actions[a];
            }
    keys_[player][action] = scan;
    return nullptr;
}

// Each player has a pad of their own: a button in use by another action of the player is taken from there.
const char *KeyboardBindings::assign_pad(int player, Action action, int input, std::string *moved)
{
    if (pad_fixed(action)) return "D PAD AND STICK";
    if (pad_name(input).empty()) return "BUTTON UNAVAILABLE";
    if (pads_[player][action] == input) return nullptr;
    for (int a = 0; a < Count; ++a)
        if (pads_[player][a] == input) {
            pads_[player][a] = kPadNone;
            if (moved) *moved = actions[a];
        }
    pads_[player][action] = input;
    return nullptr;
}

// The file: two lines of keys (player 1, 2; 0 = none), then (older files have none) two lines of pad inputs.
void KeyboardBindings::load(const std::string &path)
{
    std::ifstream file(path);
    KeyboardBindings candidate;
    std::array<bool, SDL_NUM_SCANCODES> used{};
    for (auto &layout : candidate.keys_)
        for (auto &scan : layout) {
            if (!(file >> scan) || scan < 0 || scan >= SDL_NUM_SCANCODES) return;
            if (scan == 0) continue;  // none
            if (key_name(scan).empty() || used[scan]) return;
            used[scan] = true;
        }
    file >> std::ws;
    if (!file.eof()) {
        for (auto &layout : candidate.pads_) {
            std::array<bool, 128> taken{};
            for (int a = 0; a < Count; ++a) {
                int &input = layout[a];
                if (!(file >> input)) return;
                if (input == kPadNone) continue;
                if (pad_fixed(static_cast<Action>(a)) || input < 0 || input >= 128 || pad_name(input).empty() ||
                    taken[input])
                    return;
                taken[input] = true;
            }
        }
        file >> std::ws;
        if (!file.eof()) return;
    }
    *this = candidate;
}

bool KeyboardBindings::save(const std::string &path) const
{
    if (path.empty()) return true;
    const auto tmp = path + "." + std::to_string(std::random_device{}()) + ".tmp";
    std::ofstream file(tmp);
    for (const auto &layout : keys_) {
        for (int scan : layout) file << scan << ' ';
        file << '\n';
    }
    for (const auto &layout : pads_) {
        for (int input : layout) file << input << ' ';
        file << '\n';
    }
    file.close();
    std::error_code ec;
    if (file) std::filesystem::rename(tmp, path, ec);
    if (file && !ec) return true;
    std::filesystem::remove(tmp, ec);
    return false;
}

ArcadeInput KeyboardBindings::sample(const uint8_t *k) const
{
    ArcadeInput in;
    for (int p = 0; p < 2; ++p)
        for (int a = 0; a < Count; ++a)
            if (keys_[p][a] && k[keys_[p][a]]) in.player[p] |= buttons[a];
    in.coin1 = k[SDL_SCANCODE_5] != 0;
    in.coin2 = k[SDL_SCANCODE_6] != 0;
    in.test = k[SDL_SCANCODE_F2] != 0;
    in.service = k[SDL_SCANCODE_F3] != 0;
    return in;
}

ArcadeInput read_keyboard(const KeyboardBindings &bindings)
{
    return bindings.sample(SDL_GetKeyboardState(nullptr));
}

Gamepads::~Gamepads()
{
    for (void *pad : pads_)
        if (pad) SDL_GameControllerClose(static_cast<SDL_GameController *>(pad));
}

void Gamepads::handle(const SDL_Event &e)
{
    if (e.type == SDL_CONTROLLERDEVICEADDED) {
        if (!SDL_IsGameController(e.cdevice.which)) return;
        const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(e.cdevice.which);
        if (player_of(id) >= 0) return;  // opened already (SDL reports the pads present at start up too)
        for (void *&slot : pads_)
            if (!slot) {
                slot = SDL_GameControllerOpen(e.cdevice.which);
                return;
            }
    } else if (e.type == SDL_CONTROLLERDEVICEREMOVED) {
        const int p = player_of(e.cdevice.which);
        if (p < 0) return;
        SDL_GameControllerClose(static_cast<SDL_GameController *>(pads_[p]));
        pads_[p] = nullptr;
    }
}

int Gamepads::player_of(int instance_id) const
{
    for (int p = 0; p < 2; ++p)
        if (pads_[p] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(
                            static_cast<SDL_GameController *>(pads_[p]))) == instance_id)
            return p;
    return -1;
}

PadFamily Gamepads::family(int player) const
{
    if (!pads_[player]) return PadXbox;
    switch (SDL_GameControllerGetType(static_cast<SDL_GameController *>(pads_[player]))) {
    case SDL_CONTROLLER_TYPE_PS3:
    case SDL_CONTROLLER_TYPE_PS4:
    case SDL_CONTROLLER_TYPE_PS5: return PadPlayStation;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return PadNintendo;
    default: return PadXbox;
    }
}

void Gamepads::sample(const KeyboardBindings &b, ArcadeInput &in) const
{
    for (int p = 0; p < 2; ++p) {
        auto *pad = static_cast<SDL_GameController *>(pads_[p]);
        if (!pad) continue;
        auto pressed = [pad](int input) {
            if (input == kPadLeftTrigger)
                return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > kTriggerThreshold;
            if (input == kPadRightTrigger)
                return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > kTriggerThreshold;
            return input >= 0 && SDL_GameControllerGetButton(pad, static_cast<SDL_GameControllerButton>(input)) != 0;
        };
        const int x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
        const int y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
        uint16_t bits = 0;
        if (pressed(SDL_CONTROLLER_BUTTON_DPAD_UP) || y < -kStickThreshold) bits |= BTN_UP;
        if (pressed(SDL_CONTROLLER_BUTTON_DPAD_DOWN) || y > kStickThreshold) bits |= BTN_DOWN;
        if (pressed(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || x < -kStickThreshold) bits |= BTN_LEFT;
        if (pressed(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || x > kStickThreshold) bits |= BTN_RIGHT;
        for (int a = KB::Run; a < KB::Count; ++a)
            if (pressed(b.pad(p, static_cast<KB::Action>(a)))) bits |= buttons[a];
        in.player[p] |= bits;
    }
}

int Gamepads::bindable(const SDL_Event &e)
{
    if (e.type == SDL_CONTROLLERBUTTONDOWN)
        return KB::pad_name(e.cbutton.button).empty() ? kPadNone : e.cbutton.button;
    if (e.type == SDL_CONTROLLERAXISMOTION && e.caxis.value > kTriggerThreshold) {
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) return kPadLeftTrigger;
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) return kPadRightTrigger;
    }
    return kPadNone;
}

bool Gamepads::is_pause(const SDL_Event &e)
{
    return e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK;
}

bool apply_action_names(const char *names, ArcadeInput &in)
{
    static const struct {
        const char *name;
        uint16_t bit;
    } kButtons[] = {
        {"up", BTN_UP},       {"down", BTN_DOWN},   {"left", BTN_LEFT},          {"right", BTN_RIGHT},
        {"punch", BTN_PUNCH}, {"block", BTN_BLOCK}, {"spunch", BTN_SUPER_PUNCH}, {"kick", BTN_KICK},
        {"skick", BTN_SUPER_KICK}, {"start", BTN_START},
    };
    std::string all(names);
    size_t pos = 0;
    while (pos <= all.size()) {
        size_t end = all.find('+', pos);
        if (end == std::string::npos) end = all.size();
        std::string tok = all.substr(pos, end - pos);
        pos = end + 1;
        if (tok.empty()) continue;
        if (tok == "pause") { in.player[0] |= BTN_PAUSE; continue; }
        if (tok == "coin1") { in.coin1 = true; continue; }
        if (tok == "coin2") { in.coin2 = true; continue; }
        if (tok == "test") { in.test = true; continue; }
        if (tok == "service") { in.service = true; continue; }
        const char last = tok.back();
        if (last != '1' && last != '2') return false;
        const int player = last - '1';
        tok.pop_back();
        bool found = false;
        for (const auto &b : kButtons)
            if (tok == b.name) {
                in.player[player] |= b.bit;
                found = true;
            }
        if (!found) return false;
    }
    return true;
}

}  // namespace wwf

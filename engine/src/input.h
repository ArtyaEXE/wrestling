// Engine-side input: what the players do, independent of how the arcade board wired it.
#pragma once
#include <array>
#include <cstdint>
#include <string>

union SDL_Event;

namespace wwf {

enum Button : uint16_t {
    BTN_UP = 1 << 0,
    BTN_DOWN = 1 << 1,
    BTN_LEFT = 1 << 2,
    BTN_RIGHT = 1 << 3,
    BTN_PUNCH = 1 << 4,
    BTN_BLOCK = 1 << 5,
    BTN_SUPER_PUNCH = 1 << 6,
    BTN_KICK = 1 << 7,
    BTN_SUPER_KICK = 1 << 8,
    BTN_START = 1 << 9,
    BTN_PAUSE = 1 << 10,  // front end only
};

struct ArcadeInput {
    uint16_t player[2] = {0, 0};  // Button bits per player
    bool coin1 = false, coin2 = false;
    bool test = false, service = false;
};

// A gamepad input: an SDL_GameControllerButton, or one of the triggers.
constexpr int kPadNone = -1, kPadLeftTrigger = 100, kPadRightTrigger = 101;

// The players' physical controls, local preferences (network and scripted input use Button bits): per player a
// keyboard key (SDL scancode, 0 = none) and a gamepad input (kPadNone = none) for each action. On the gamepad the
// directions are the d-pad and the left stick, always. Assigning a key or button that is in use takes it from where
// it was (that action is left without one), as most games do.
class KeyboardBindings {
public:
    enum Action { Up, Down, Left, Right, Run, Start, Punch, SuperPunch, Kick, SuperKick, Block, Count };
    KeyboardBindings();
    int key(int player, Action action) const { return keys_[player][action]; }
    int pad(int player, Action action) const { return pads_[player][action]; }
    static bool pad_fixed(Action action) { return action <= Right; }  // the d-pad and the left stick
    static const char *action_name(Action action);
    static std::string key_name(int scan);       // "" for a key that cannot be bound
    static std::string pad_name(int input, int family = 0);  // family: PadFamily of the pad (labels differ)
    // Returns null when done, else why not; `moved` (if given) names the action the key or button was taken from.
    const char *assign(int player, Action action, int scan, std::string *moved = nullptr);
    const char *assign_pad(int player, Action action, int input, std::string *moved = nullptr);
    void load(const std::string &path);
    bool save(const std::string &path) const;
    ArcadeInput sample(const uint8_t *state) const;
private:
    std::array<std::array<int, Count>, 2> keys_;
    std::array<std::array<int, Count>, 2> pads_;
};
ArcadeInput read_keyboard(const KeyboardBindings &bindings);

// How a pad labels its buttons.
enum PadFamily { PadXbox, PadPlayStation, PadNintendo };

// The connected gamepads: the first is player 1's, the second player 2's (hot-plugged as they come and go).
class Gamepads {
public:
    ~Gamepads();
    void handle(const SDL_Event &event);  // device added / removed
    int player_of(int instance_id) const;  // 0 / 1, -1 if not one of ours
    bool connected(int player) const { return pads_[player] != nullptr; }
    PadFamily family(int player) const;
    void sample(const KeyboardBindings &bindings, ArcadeInput &in) const;  // adds the pads' buttons
    // A pad press as a bindable input (button or trigger crossing its threshold), else kPadNone.
    static int bindable(const SDL_Event &event);
    // The pad's Back / View / Select / Share button: the front end's pause.
    static bool is_pause(const SDL_Event &event);
private:
    std::array<void *, 2> pads_{};  // SDL_GameController
};

// "punch1", "up2", "coin1", "start1+up1", ... -> sets bits/flags in `in`. Returns false on an unknown name.
bool apply_action_names(const char *names, ArcadeInput &in);

}  // namespace wwf

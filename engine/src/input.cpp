#include "input.h"

#include <SDL.h>

#include <cstring>
#include <string>

namespace wwf {

namespace {

struct KeyMap {
    SDL_Scancode up, down, left, right, punch, block, spunch, kick, skick, start, run;
};

// The buttons as a 2 x 3 block, like the cabinet's two rows: top super punch, block, super kick; bottom punch, run
// (punch and kick at once), kick. Player 1: W A S D and G H J over V B N, Enter start. Player 2: the arrows and the
// keypad's 7 8 9 over 4 5 6, the keypad's Enter start.
const KeyMap kKeys[2] = {
    {SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D, SDL_SCANCODE_V, SDL_SCANCODE_H,
     SDL_SCANCODE_G, SDL_SCANCODE_N, SDL_SCANCODE_J, SDL_SCANCODE_RETURN, SDL_SCANCODE_B},
    {SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_8,
     SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_9, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_KP_5},
};

}  // namespace

ArcadeInput read_keyboard()
{
    const Uint8 *k = SDL_GetKeyboardState(nullptr);
    ArcadeInput in;
    for (int p = 0; p < 2; p++) {
        const KeyMap &m = kKeys[p];
        uint16_t b = 0;
        const bool run = k[m.run] != 0;
        if (k[m.up]) b |= BTN_UP;
        if (k[m.down]) b |= BTN_DOWN;
        if (k[m.left]) b |= BTN_LEFT;
        if (k[m.right]) b |= BTN_RIGHT;
        if (run || k[m.punch]) b |= BTN_PUNCH;
        if (k[m.block]) b |= BTN_BLOCK;
        if (k[m.spunch]) b |= BTN_SUPER_PUNCH;
        if (run || k[m.kick]) b |= BTN_KICK;
        if (k[m.skick]) b |= BTN_SUPER_KICK;
        if (k[m.start]) b |= BTN_START;
        in.player[p] = b;
    }
    in.coin1 = k[SDL_SCANCODE_5] != 0;
    in.coin2 = k[SDL_SCANCODE_6] != 0;
    in.test = k[SDL_SCANCODE_F2] != 0;
    in.service = k[SDL_SCANCODE_F3] != 0;
    return in;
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

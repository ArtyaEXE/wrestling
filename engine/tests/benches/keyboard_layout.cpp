#include "input.h"

#include <SDL_scancode.h>
#include <cstdio>

namespace {
using K = wwf::KeyboardBindings;

int check(const K &b, int player, K::Action action, SDL_Scancode want)
{
    const int got = b.key(player, action);
    if (got != want) {
        std::fprintf(stderr, "%s P%d: %d, want %d\n", K::action_name(action), player + 1, got, want);
        return 1;
    }
    return 0;
}
}  // namespace

// The defaults without a settings file: the layout the documentation and the arcade list use.
int main()
{
    K bindings;
    int bad = 0;
    const struct {
        K::Action action;
        SDL_Scancode scan;
    } p1[] = {
        {K::Up, SDL_SCANCODE_W},       {K::Down, SDL_SCANCODE_S},       {K::Left, SDL_SCANCODE_A},
        {K::Right, SDL_SCANCODE_D},    {K::Run, SDL_SCANCODE_H},        {K::Start, SDL_SCANCODE_RETURN},
        {K::Punch, SDL_SCANCODE_G},    {K::SuperPunch, SDL_SCANCODE_J}, {K::Kick, SDL_SCANCODE_V},
        {K::SuperKick, SDL_SCANCODE_N}, {K::Block, SDL_SCANCODE_B},
    };
    for (const auto &row : p1) bad += check(bindings, 0, row.action, row.scan);
    const struct {
        K::Action action;
        SDL_Scancode scan;
    } p2[] = {
        {K::Up, SDL_SCANCODE_UP},         {K::Down, SDL_SCANCODE_DOWN},     {K::Left, SDL_SCANCODE_LEFT},
        {K::Right, SDL_SCANCODE_RIGHT},   {K::Run, SDL_SCANCODE_KP_5},      {K::Start, SDL_SCANCODE_KP_ENTER},
        {K::Punch, SDL_SCANCODE_KP_4},    {K::SuperPunch, SDL_SCANCODE_KP_7}, {K::Kick, SDL_SCANCODE_KP_6},
        {K::SuperKick, SDL_SCANCODE_KP_9}, {K::Block, SDL_SCANCODE_KP_8},
    };
    for (const auto &row : p2) bad += check(bindings, 1, row.action, row.scan);
    if (!bad) std::printf("default keyboard layout: P1 G/H/J and V/B/N, P2 keypad\n");
    return bad ? 1 : 0;
}

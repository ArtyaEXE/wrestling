#pragma once

#include "game/game.h"

namespace wwf::game {

struct AnimationSoundCall {
    uint32_t owner, track, continuation;
    unsigned omitted_frames;
};

void bind_animation_sounds(const Symbols &s);
std::optional<bool> run_animation_sound(gsp_t *c, uint32_t address, AnimationSoundCall &call);

}

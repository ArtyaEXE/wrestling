#pragma once
#include "game/animation_checks.h"

namespace wwf::game::animation_check_state {
struct Match { uint32_t tick, rumble, wrestlers, roster; };
extern Match match;
extern native::Probe backward, slide, drift, redirected, recent, expired, knockout, dead;
}

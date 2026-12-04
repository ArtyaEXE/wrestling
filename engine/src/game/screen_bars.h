#pragma once
#include "game/mproc.h"

namespace wwf::game {
bool register_screen_bars(const Symbols &s);
void prepare_screen_bars(gsp_t *c, uint32_t even_origin, uint32_t odd_origin, uint32_t size);
}

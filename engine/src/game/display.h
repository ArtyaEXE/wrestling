#pragma once
#include "game/game.h"

namespace wwf::game {
using DmaDrawFn = void (*)(void *, const uint16_t regs[12]);
void set_dma_draw(DmaDrawFn draw, void *user);
bool queue_display_list(gsp_t *c, bool background);
bool start_dma_interrupt(gsp_t *c, uint32_t return_pc);
bool register_display_dma(const SymbolLookup &sym, std::string &error);
}

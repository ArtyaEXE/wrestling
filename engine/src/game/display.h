#pragma once
#include "game/game.h"

namespace wwf::game {
using DmaDrawFn = void (*)(void *, const uint16_t regs[12]);
void set_dma_draw(DmaDrawFn draw, void *user);
enum class FlashColor { red, white };
void flash_wrestling_screen(gsp_t *c, FlashColor color);
void clear_display_objects(gsp_t *c);
enum class DisplayPixels { clear, preserve };
void initialize_game_display(gsp_t *c, DisplayPixels pixels = DisplayPixels::clear);
void clear_background_bits(gsp_t *c, uint32_t bits);
void disable_page_flip(gsp_t *c, uint32_t flip, uint32_t page);
bool bind_display_dma(const Symbols &s);
bool draw_display_frame(gsp_t *c);
bool queue_display_list(gsp_t *c, bool background);
bool start_dma_interrupt(gsp_t *c, uint32_t return_pc);
bool register_display_dma(const SymbolLookup &sym, std::string &error);
}

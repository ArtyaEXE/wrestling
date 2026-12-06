#pragma once
#include "game/game.h"
#include "game/draw_queue.h"

namespace wwf::game {
enum class FlashColor { red, white };
void bind_manual_draw_queue(const Symbols &s);
void queue_unscaled_draw(gsp_t *c);
void flash_wrestling_screen(gsp_t *c, FlashColor color);
void clear_display_objects(gsp_t *c);
enum class DisplayPixels { clear, preserve };
bool set_game_display_blank(gsp_t *c, bool blank);
void initialize_game_display(gsp_t *c, DisplayPixels pixels = DisplayPixels::clear);
void clear_background_bits(gsp_t *c, uint32_t bits);
void disable_page_flip(gsp_t *c);
bool bind_display_dma(const Symbols &s);
struct DisplayPage {
    uint32_t x, y;
};
bool register_progress_overlays(const Symbols &s);
using DisplayOverlay = bool (*)(gsp_t *, DisplayPage);
DisplayOverlay find_display_overlay(uint32_t address);
bool is_screen_scale_overlay(uint32_t address);
void draw_screen_scale(gsp_t *c, uint32_t address, unsigned target_row);
bool is_dcs_logo_overlay(uint32_t address);
void draw_dcs_logo(gsp_t *c, uint32_t address, DisplayPage page);
bool draw_display_frame(gsp_t *c);
bool enqueue_sprite(gsp_t *c, uint32_t trap_return);
bool queue_display_list(gsp_t *c, bool background);
uint32_t append_display_command(gsp_t *c, const DrawCommand &command);
uint32_t display_queue_count(gsp_t *c);
void discard_display_queue(gsp_t *c);
bool deliver_dma(gsp_t *c, uint32_t return_pc);
bool drain_pending_dma(gsp_t *c, uint32_t return_pc);
bool service_display_interrupts(gsp_t *c, uint32_t return_pc);
bool start_dma_interrupt(gsp_t *c, uint32_t return_pc);
bool register_display_dma(const SymbolLookup &sym, std::string &error);
}

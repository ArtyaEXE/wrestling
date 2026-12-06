#pragma once
#include "game/game.h"
#include "game/frame_timing.h"
#include "game/interrupt.h"

namespace wwf::game {
uint32_t read_frame_word(gsp_t *c, FrameWord field);
void write_frame_word(gsp_t *c, FrameWord field, uint32_t value);
bool display_interrupt_ready(const gsp_t *c);
bool can_deliver_display_tick(const InterruptState &state, gsp_t *c, uint32_t entry);
bool deliver_display_tick(gsp_t *c, uint32_t entry, InterruptState &state);
bool handle_frame_interrupt(gsp_t *c, InterruptState &state);
int frame_interrupt(gsp_t *c);
void sample_switch_stack(gsp_t *c);
bool register_frame_interrupt(const SymbolLookup &sym, std::string &error);
}

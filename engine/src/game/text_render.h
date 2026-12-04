#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_text_render(const Symbols &s);
bool print_message(gsp_t *c);
bool setup_message(gsp_t *c);
void decompress_message(gsp_t *c, uint32_t buffer);
bool print_centered_buffer_with_z(gsp_t *c);
bool format_decimal_text(gsp_t *c);
bool copy_formatted_text(gsp_t *c);
bool append_formatted_text(gsp_t *c);
bool copy_rom_text(gsp_t *c);
bool append_rom_text(gsp_t *c);
bool print_centered_text(gsp_t *c);
bool print_left_buffer(gsp_t *c);
bool print_left_operand(gsp_t *c);
bool print_centered_buffer(gsp_t *c);
bool print_right_buffer(gsp_t *c);
bool print_buffer_with_z(gsp_t *c);
void decimal_digits(gsp_t *c);
}

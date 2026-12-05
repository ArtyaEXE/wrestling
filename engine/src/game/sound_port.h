#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_sound_port(const Symbols &s);
void reset_sound_output(gsp_t *c);
void pulse_sound_output(gsp_t *c, uint8_t byte);
bool silence_demo_sound(gsp_t *c);
bool send_sound_word(gsp_t *c, uint32_t command);
bool call_sound_word(gsp_t *c, uint32_t command);
bool set_master_volume(gsp_t *c);
bool apply_master_volume(gsp_t *c, uint32_t level);
bool register_sound_port(const SymbolLookup &sym,std::string &error);
}

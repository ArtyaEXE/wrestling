#pragma once
#include "game/game.h"

namespace wwf::game {
namespace sound_data { enum class ClipTable; }
enum class MatSound { walk, run, bounce, heavy_landing };
struct MatSoundCue { uint32_t leading_command, variant_table; sound_data::ClipTable clips; };
MatSoundCue mat_sound_cue(MatSound sound);
uint32_t walking_sound(uint32_t beam);
void bind_mat_sounds(const Symbols &s);
bool call_mat_sound(gsp_t *c, MatSound sound);
bool register_mat_sounds(const SymbolLookup &sym, std::string &error);
}

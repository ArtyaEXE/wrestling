#pragma once
#include "game/game.h"

namespace wwf::game {
using SequenceCallback = bool (*)(gsp_t *);
void bind_sequence_callbacks(const Symbols &s);
SequenceCallback sequence_callback(uint32_t address);
bool apply_bam_reappearance_position(gsp_t *c);
}

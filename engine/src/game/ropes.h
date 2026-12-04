#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
bool register_rope_process(const SymbolLookup &sym,std::string &error);
void bind_rope_commands(const Symbols &s);
bool shake_all_ropes(gsp_t *c);
struct RopeCommand {
    uint32_t bank, operation, variant;
    std::optional<uint32_t> spring_position;
};
bool apply_rope_command(gsp_t *c, const RopeCommand &command);
bool send_rope_command(gsp_t *c, const RopeCommand &command, unsigned suspended_frames);
bool try_bounce_side_rope(gsp_t *c, uint32_t bank);
struct ArenaRopeBounce {
    uint32_t blocked_directions;
    bool ok;
};
ArenaRopeBounce bounce_arena_rope(gsp_t *c, uint32_t bank, uint32_t blocked_directions,
                                 bool holding, bool original_caller);
void apply_rope_depth(gsp_t *c, uint32_t slot, uint32_t segment, uint32_t mode);
bool set_rope_depth(gsp_t *c, uint32_t slot, uint32_t segment, uint32_t mode, unsigned suspended_frames);
struct RingLineSample {
    uint32_t x, cursor, limit;
    bool in_range;
};
RingLineSample sample_ring_line(gsp_t *c, uint32_t table, uint32_t z);
uint32_t calc_line_x_for(gsp_t *c, uint32_t line, uint32_t wrestler);
bool register_rope_commands(const SymbolLookup &sym,std::string &error);
void bind_rope_animation(const Symbols &s);
bool update_rope(gsp_t *c);
bool register_rope_animation(const SymbolLookup &sym,std::string &error);
}

#pragma once

#include <cstdint>

namespace wwf::game {
struct Symbols;

enum class ReactionAnimation {
    knockdown, lose_balance, quick_knee, clothesline_fall, dizzy_bounce, earslap_head, buzz,
    block, block_flail, turnbuckle_fall, sanded_head, projectile_body, fall_back, speed_kick_fall, burn, count,
};

enum class FacingReactionAnimation {
    head_hit, head_hit2, head_hit3, jump_kick_head, knee_hit, body_hit, run_bounce, gate_bounce, speed_kick_head, count,
};

void bind_reaction_animations(const Symbols &s);
void bind_gate_reaction(const Symbols &s);
uint32_t reaction_animation(ReactionAnimation reaction, uint32_t wrestler);
uint32_t facing_reaction_animation(FacingReactionAnimation reaction, uint32_t wrestler, bool facing_up);

constexpr unsigned kProjectileSplatCount = 3;
constexpr uint32_t projectile_splat_slot(uint32_t id) { return id < kProjectileSplatCount ? id : 0; }
uint32_t projectile_splat_animation(uint32_t slot);
}

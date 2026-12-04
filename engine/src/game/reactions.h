#pragma once
#include "game/wrestler_hit.h"

namespace wwf::game {
bool register_reactions(const SymbolLookup &sym, std::string &error);
bool prepare_strike_reaction(gsp_t *c, StrikeActors actors);
bool react_dead_or_dying(gsp_t *c);
void bind_puppet_reaction(const Symbols &s);
bool attach_strike_puppet(gsp_t *c, StrikeActors actors);
bool react_puppet_even_if_dead(gsp_t *c);
bool react_ontbukl(gsp_t *c, StrikeActors actors);

enum class ImpactAnimation { fall_back, hit_on_ground };
void bind_impact_animations(const Symbols &s);
uint32_t impact_animation(uint32_t wrestler, ImpactAnimation impact);
uint32_t fighter_impact_animation(gsp_t *c, uint32_t fighter, ImpactAnimation impact);

struct ProjectileContact {
    uint32_t projectile;
    uint32_t wrestler;
    uint32_t near_depth;
};

bool react_special(gsp_t *c, ProjectileContact contact);

struct StrikeEffects {
    int16_t damage;
    uint16_t movement;
};

// Retains the two visible work-RAM words for original entry points and snapshots.
void publish_strike_effects(gsp_t *c, const StrikeEffects &effects);
uint32_t strike_reaction_address(uint32_t mode);
bool react_dispatch(gsp_t *c, uint32_t mode, StrikeActors actors, StrikeEffects &effects);
}

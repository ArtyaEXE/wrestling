#pragma once
#include "game/game.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace impact_fields {
// Process-local fields from SPECIAL.ASM's STRUCTPD for impact and dizziness effects.
constexpr uint32_t kX = eq::mproc::PDATA + 32, kY = kX + 32, kZ = kY + 32;
constexpr uint32_t kOwner = kZ + 96, kStarTable = kOwner + 64;
constexpr uint32_t kAnim = eq::mproc::PDATA, kXVelocity = kZ + 16, kYVelocity = kXVelocity + 32;
constexpr uint32_t kFlags = kYVelocity + 32, kPalette = kOwner + 32;
}

void bind_special_collision_lists(const Symbols &s);
void remove_collision_object(gsp_t *c);
void bind_projectile_collision(const Symbols &s);
bool collide_projectiles(gsp_t *c, uint32_t first, uint32_t second);

enum class ImpactKind { regular, fire_kick, fire_punch, uppercut, pin, salt, flying_kick };
struct AnimationParticleCall {
    ProcessTask parent;
    uint32_t callback_address;
    unsigned omitted_frames;
};
std::optional<uint32_t> spawn_animation_particle(gsp_t *c, const ProcessTask &parent, uint32_t wake);
std::optional<uint32_t> spawn_particle_for_task(gsp_t *c, const ProcessTask &parent, uint32_t wake);
bool uses_particle_task_state(const gsp_t *c);
std::optional<bool> try_animation_impact(gsp_t *c, const AnimationParticleCall &call, ImpactKind kind);
template<ImpactKind Kind>
std::optional<bool> try_animation_impact(gsp_t *c, const AnimationParticleCall &call)
{
    return try_animation_impact(c, call, Kind);
}
bool request_impact(gsp_t *c, ImpactKind kind);
bool request_impact_answer(gsp_t *c, ImpactKind kind, bool &answer);
template<ImpactKind Kind> bool request_impact(gsp_t *c) { return request_impact(c, Kind); }
void bind_impact_emitters(const Symbols &s);
bool register_impact_emitters(const Symbols &s);
void place_fountain_particle(gsp_t *c, uint32_t child, uint32_t owner, unsigned rng_offset = 32);
void write_impact_depth(gsp_t *c, uint32_t child, uint32_t owner, uint32_t z);

void bind_sweat(const Symbols &s);
void bind_animation_particles(const Symbols &s);
void bind_eye_particles(const Symbols &s);

bool broken_arm_blood(gsp_t *c);
std::optional<bool> try_animation_blood(gsp_t *c, const AnimationParticleCall &call);
uint32_t particle_random(gsp_t *c, uint32_t limit);
bool create_particle_object(gsp_t *c);
bool create_particle_shadow(gsp_t *c);
void advance_particle(gsp_t *c);
void advance_particle_motion(gsp_t *c, uint32_t particle);
void bounce_particle(gsp_t *c);
void place_particle(gsp_t *c);
void place_foreground_particle(gsp_t *c, uint32_t particle);
void place_particle_with_shadow(gsp_t *c);
bool animate_particle(gsp_t *c);
bool change_particle_animation(gsp_t *c);
bool advance_particle_frames(gsp_t *c, uint32_t particle, unsigned caller_slots = 0);
bool start_particle_frames(gsp_t *c, uint32_t particle, uint32_t animation);
void apply_particle_image(gsp_t *c, uint32_t sprite, uint32_t image);
bool scatter_eyes(gsp_t *c);
std::optional<bool> try_animation_eyes(gsp_t *c, const AnimationParticleCall &call);
bool spawn_eye_particles(gsp_t *c, ProcessTask task, unsigned caller_slots);
int run_eye_particle(gsp_t *c, ProcessTask task, bool starting);
namespace eye_particles {
struct Addresses {
    uint32_t entry, child, image, animations, wake, sleeper, end;
};
extern Addresses eyes;
extern native::Probe emitted, tick, bounce;
}
bool request_salt_bucket(gsp_t *c);
bool request_salt_bucket_answer(gsp_t *c, bool &answer);
std::optional<bool> try_animation_salt_bucket(gsp_t *c, const AnimationParticleCall &call);
bool create_dizzy_process(gsp_t *c);

bool register_particle_sweat(const SymbolLookup &sym, std::string &error);
bool register_particle_debris(const SymbolLookup &sym, std::string &error);
bool register_particle_eyes(const SymbolLookup &sym, std::string &error);
bool register_particle_effects(const SymbolLookup &sym, std::string &error);
bool register_particle_animation(const SymbolLookup &sym, std::string &error);
bool register_particle_motion(const SymbolLookup &sym, std::string &error);
} // namespace wwf::game

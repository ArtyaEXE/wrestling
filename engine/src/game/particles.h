#pragma once
#include "game/game.h"

namespace wwf::game {
bool register_particle_debris(const SymbolLookup &sym, std::string &error);
bool register_particle_eyes(const SymbolLookup &sym, std::string &error);
uint32_t particle_random(gsp_t *c, uint32_t limit);
bool create_particle_object(gsp_t *c);
bool create_particle_shadow(gsp_t *c);
void advance_particle(gsp_t *c);
void bounce_particle(gsp_t *c);
void place_particle(gsp_t *c);
void place_particle_with_shadow(gsp_t *c);
bool animate_particle(gsp_t *c);
bool change_particle_animation(gsp_t *c);
void apply_particle_image(gsp_t *c, uint32_t sprite, uint32_t image);
void bind_animation_particles(const Symbols &s);
void bind_eye_particles(const Symbols &s);
bool scatter_eyes(gsp_t *c);
bool request_salt_bucket(gsp_t *c);
bool create_dizzy_process(gsp_t *c);
bool register_particle_effects(const SymbolLookup &sym, std::string &error);
bool register_particle_animation(const SymbolLookup &sym, std::string &error);
bool register_particle_motion(const SymbolLookup &sym, std::string &error);
}

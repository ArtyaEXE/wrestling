// SPECIAL.ASM: particle movement in world coordinates and projection onto foreground sprites.
#include "game/particles.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace D = eq::display;
uint32_t frame_count;
native::Probe stepped("sp_velocity_add: moved"), bounced("sp_standard_bounce: off the ground"),
              outside("sp_update_pos: outside, below the mat"), single_outside("sp_update_pos_single: outside, below the mat");

void project(gsp_t *c, bool with_shadow)
{
    const auto process = c->r[A13];
    const auto sprite = rd_long(c, process + P::SP_OBJ);
    c->r[A8] = sprite;
    if (with_shadow) c->r[A9] = rd_long(c, process + P::SP_SHADOW_OBJ);
    auto depth = rd_long(c, process + P::SP_OBJ_ZPOS) | (0x1000u << 16);
    c->r[A14] = rd_word(c, process + P::SP_INRING);
    if (c->r[A14] && static_cast<int32_t>(depth) <= (0x15ac << 16)) {
        native::hit(with_shadow ? outside : single_outside);
        depth -= 0x1e5u << 16;
    }
    wr_long(c, sprite + D::OZVAL, depth);
    const auto x = rd_long(c, process + P::SP_OBJ_XPOS);
    wr_long(c, sprite + D::OXVAL, x);
    const auto projected_y = rd_word(c, process + P::SP_OBJ_ZPOSINT) * eq::ring::Y_SCALE_MULTIPLIER;
    c->r[A0] = rd_long(c, process + P::SP_OBJ_YPOS);
    c->r[A1] = gsp_sub(c, projected_y, c->r[A0], 0);
    c->r[A2] = projected_y;
    wr_long(c, sprite + D::OYVAL, c->r[A1]);
    if (with_shadow) {
        const auto shadow = c->r[A9];
        wr_long(c, shadow + D::OZVAL, depth);
        wr_long(c, shadow + D::OXVAL, x);
        c->r[A2] = gsp_sub(c, projected_y, rd_long(c, process + P::SP_GROUND_Y), 0);
        wr_long(c, shadow + D::OYVAL, c->r[A2]);
        const auto whole_x = rd_word(c, shadow + D::OXPOS);
        c->r[A1] = rd_word(c, shadow + D::OYPOS) & 1;
        c->r[A0] = ((whole_x & ~1u) | (rd_word(c, frame_count) & 1)) ^ c->r[A1];
        wr_word(c, shadow + D::OXPOS, c->r[A0]);
    }
    const auto control = rd_word(c, process + P::SP_OBJCONTROL);
    GSP_NZ(c, control);
    c->v = 0;
    c->r[A7] = control & 0x3fu;
    c->z = !c->r[A7];
    write_raw(c, sprite + D::OCTRL, 6, c->r[A7]);
    c->fs[0] = 16;
    c->fe[0] = 1;
}

template<void (*Routine)(gsp_t *)>
int entry(gsp_t *c) { Routine(c); return returns(c); }

struct Motion { uint32_t gravity, z, velocity; };

Motion move_particle(gsp_t *c, uint32_t process)
{
    native::hit(stepped);
    wr_long(c, process + P::SP_OBJ_XPOS, rd_long(c, process + P::SP_OBJ_XPOS) + rd_long(c, process + P::SP_OBJ_XVEL));
    const auto gravity = rd_long(c, process + P::SP_GRAVITY);
    const auto vy = rd_long(c, process + P::SP_OBJ_YVEL) - gravity;
    wr_long(c, process + P::SP_OBJ_YVEL, vy);
    wr_long(c, process + P::SP_OBJ_YPOS, rd_long(c, process + P::SP_OBJ_YPOS) + vy);
    const auto z = rd_long(c, process + P::SP_OBJ_ZPOS);
    const auto velocity = rd_long(c, process + P::SP_OBJ_ZVEL);
    wr_long(c, process + P::SP_OBJ_ZPOS, z + velocity);
    return {gravity, z, velocity};
}
} // namespace

uint32_t particle_random(gsp_t *c, uint32_t limit)
{
    return draw_zero_to(c, limit);
}

std::optional<uint32_t> spawn_animation_particle(gsp_t *c, const ProcessTask &parent, uint32_t wake)
{
    const auto child = spawn_process(c, parent.slot, eq::game::DEBRIS_PID, wake, parent.locals);
    if (child) project_process_creation(c, *child, eq::game::DEBRIS_PID, wake);
    return child;
}

std::optional<uint32_t> spawn_particle_for_task(gsp_t *c, const ProcessTask &parent, uint32_t wake)
{
    if (const auto child = spawn_animation_particle(c, parent, wake)) return child;
    return create_child_with_diagnostics(c, parent.slot, eq::game::DEBRIS_PID, wake, parent.locals, 0);
}

bool uses_particle_task_state(const gsp_t *c)
{
    return c->running_slice == GSP_DIRECT_TASK && c->fs[0] == 16 && c->fe[0] && c->fs[1] == 32 &&
           !c->trace && !c->block_profile;
}

std::optional<bool> try_animation_eyes(gsp_t *c, const AnimationParticleCall &call)
{
    const auto child = eye_particles::eyes.child;
    if (!can_spawn_processes(c, child, 5)) return std::nullopt;
    native::hit(eye_particles::emitted);
    auto parent = call.parent;
    parent.locals.a11 = parent.slot;
    for (auto count = draw_zero_to(c, 3, (call.omitted_frames + 3) * 32) + 2; count; --count) {
        parent.locals.a9 = count;
        if (!spawn_animation_particle(c, parent, child)) return false;
    }
    // Project the creation result for older commands. Eye tasks use their own locals.
    c->r[A9] = 0;
    c->r[A11] = parent.slot;
    return true;
}

void advance_particle(gsp_t *c)
{
    const auto [gravity, z, velocity] = move_particle(c, c->r[A13]);
    c->r[A14] = gravity;
    c->r[A0] = velocity;
    c->r[A1] = gsp_add(c, z, velocity, 0);
}

void advance_particle_motion(gsp_t *c, uint32_t particle)
{
    move_particle(c, particle);
}

void place_foreground_particle(gsp_t *c, uint32_t particle)
{
    const auto sprite = rd_long(c, particle + P::SP_OBJ);
    auto depth = rd_long(c, particle + P::SP_OBJ_ZPOS) | (0x1000u << 16);
    if (read_raw(c, particle + P::SP_INRING, 16) && static_cast<int32_t>(depth) <= (0x15ac << 16)) {
        native::hit(single_outside);
        depth -= 0x1e5u << 16;
    }
    const auto z = uint32_t(static_cast<int16_t>(read_raw(c, particle + P::SP_OBJ_ZPOSINT, 16)));
    const auto projected_y = z * eq::ring::Y_SCALE_MULTIPLIER;
    wr_long(c, sprite + D::OZVAL, depth);
    wr_long(c, sprite + D::OXVAL, rd_long(c, particle + P::SP_OBJ_XPOS));
    wr_long(c, sprite + D::OYVAL, projected_y - rd_long(c, particle + P::SP_OBJ_YPOS));
    write_raw(c, sprite + D::OCTRL, 6, read_raw(c, particle + P::SP_OBJCONTROL, 16));
}

void bounce_particle(gsp_t *c)
{
    const auto process = c->r[A13];
    c->r[A0] = rd_long(c, process + P::SP_OBJ_YVEL);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (static_cast<int32_t>(c->r[A0]) > 0) return;
    c->r[A1] = rd_long(c, process + P::SP_OBJ_YPOS);
    c->r[A14] = rd_long(c, process + P::SP_GROUND_Y);
    gsp_sub(c, c->r[A14], c->r[A1], 0);
    if (static_cast<int32_t>(c->r[A1]) >= static_cast<int32_t>(c->r[A14])) return;
    native::hit(bounced);
    wr_long(c, process + P::SP_OBJ_YPOS, c->r[A14]);
    c->r[A0] = gsp_sub(c, 0, gsp_sra(c, c->r[A0], 1), 0);
    wr_long(c, process + P::SP_OBJ_YVEL, c->r[A0]);
}

void place_particle(gsp_t *c) { project(c, false); }
void place_particle_with_shadow(gsp_t *c) { project(c, true); }

bool register_particle_motion(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    frame_count = s("PCNT");
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("sp_velocity_add"), entry<advance_particle>}, {s("sp_standard_bounce"), entry<bounce_particle>},
        {s("sp_update_pos_single"), entry<place_particle>}, {s("sp_update_pos"), entry<place_particle_with_shadow>}
    };
    if (!error.empty()) return false;
    for (auto [addr, fn] : entries) {
        if (!register_native(addr, 1, fn, "SPECIAL: particle motion")) {
            error = "cannot register particle motion";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

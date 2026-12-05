// SPECIAL.ASM: scattering eyes, their movement and their final removal.
#include "game/objects.h"
#include "game/particles.h"

namespace wwf::game {
namespace eye_particles {
Addresses eyes;
native::Probe emitted("DO_EYES: created eyes"), tick("DO_EYES #lp4: a tick"), bounce("DO_EYES: ground bounce");
}
namespace {
using namespace eye_particles;
namespace P = eq::special;
namespace W = eq::plyr;
namespace D = eq::display;

uint32_t word(gsp_t *c, uint32_t address) { return read_raw(c, address, 16); }

bool begin_eye(gsp_t *c, ProcessTask &task)
{
    const auto sprite = create_foreground_sprite(c, task.slot, {eyes.image, eq::sys::DMAWNZ, 0, 0, 0, 0, 0, 0});
    if (!sprite) return false;
    const auto owner = task.locals.a11;
    const bool flip = (word(c, owner + W::OBJ_CONTROL) & D::M_FLIPH) != 0;
    const auto control = eq::sys::DMAWNZ | (flip ? D::M_FLIPH : 0);
    wr_long(c, task.slot + P::SP_OBJ, *sprite);
    wr_word(c, task.slot + P::SP_OBJCONTROL, control);
    wr_word(c, *sprite + D::OCTRL, control);
    wr_long(c, task.slot + P::SP_OBJ_ZPOS, rd_long(c, owner + W::OBJ_ZPOS));
    const auto x = rd_long(c, owner + W::OBJ_XPOS);
    wr_long(c, task.slot + P::SP_OBJ_XPOS, flip ? x - (48u << 16) : x + (48u << 16));
    wr_long(c, task.slot + P::SP_OBJ_YPOS, rd_long(c, owner + W::OBJ_YPOS) + (100u << 16));
    wr_long(c, task.slot + P::SP_SHADOW_OBJ, 0);

    // The source held one saved word during each of the three random draws.
    const auto speed = draw_zero_to(c, 1u << 16, 64) + (1u << 16);
    wr_long(c, task.slot + P::SP_OBJ_XVEL, flip ? speed : 0u - speed);
    wr_long(c, task.slot + P::SP_OBJ_ZVEL, 0);
    wr_long(c, task.slot + P::SP_OBJ_YVEL, draw_signed_random(c, 3u << 16, 64) + (6u << 16));
    wr_long(c, task.slot + P::SP_GRAVITY, eq::game::GRAVITY);
    wr_long(c, task.slot + P::SP_GROUND_Y, word(c, owner + W::GROUND_Y) << 16);
    wr_word(c, task.slot + P::SP_DIE, 0);
    wr_word(c, task.slot + P::SP_LIFESPAN, 120);
    const auto animation = rd_long(c, eyes.animations + draw_zero_to(c, 1, 64) * 64 + (flip ? 32 : 0));
    wr_long(c, task.slot + P::SP_ANIBASE, animation);
    wr_long(c, task.slot + P::SP_ANIPC, animation);
    wr_word(c, task.slot + P::SP_ANICNT, 1);
    task.locals.a8 = *sprite;
    return advance_particle_frames(c, task.slot);
}

bool step_eye(gsp_t *c, uint32_t slot)
{
    native::hit(tick);
    advance_particle_motion(c, slot);
    place_foreground_particle(c, slot);
    if (!advance_particle_frames(c, slot)) return false;
    const auto y = static_cast<int16_t>(word(c, slot + P::SP_OBJ_YPOSINT));
    const auto floor = static_cast<int16_t>(word(c, slot + P::SP_GROUND_Y + 16));
    if (y <= floor) {
        native::hit(bounce);
        wr_word(c, slot + P::SP_OBJ_YPOSINT, floor);
        const auto velocity = rd_long(c, slot + P::SP_OBJ_YVEL);
        wr_long(c, slot + P::SP_OBJ_YVEL, (static_cast<int32_t>(velocity) >> 2) - velocity);
    }
    return true;
}
}

bool spawn_eye_particles(gsp_t *c, ProcessTask task, unsigned caller_slots)
{
    native::hit(emitted);
    task.locals.a11 = task.slot;
    for (auto remaining = draw_zero_to(c, 3, (caller_slots + 1) * 32) + 2; remaining; --remaining) {
        task.locals.a9 = remaining;
        if (spawn_process(c, task.slot, eq::game::DEBRIS_PID, eyes.child, task.locals)) continue;
        if (!create_child_with_diagnostics(c, task.slot, eq::game::DEBRIS_PID, eyes.child, task.locals, caller_slots))
            return false;
    }
    return true;
}

int run_eye_particle(gsp_t *c, ProcessTask task, bool starting)
{
    static native::Probe direct("eye particles: resumed from task data");
    native::hit(direct);
    if (starting) {
        if (!begin_eye(c, task)) return 1;
    } else {
        if (!step_eye(c, task.slot)) return 1;
        task.locals.a8 = rd_long(c, task.slot + P::SP_OBJ);
        const auto left = word(c, task.slot + P::SP_LIFESPAN) - 1;
        wr_word(c, task.slot + P::SP_LIFESPAN, left);
        if (!left) {
            if (!remove_foreground_object(c, task.locals.a8)) return 1;
            return die(c, eyes.end);
        }
    }
    return sleep_task(c, eyes.sleeper, 1, eyes.wake, task.locals);
}

void bind_eye_particles(const Symbols &s)
{
    bind_random(s);
    bind_process_lists(s);
    bind_object_lists(s);
    eyes = {s("DO_EYES"), s("CREATE_EYES"), s("SPITUP01"), s("WHICH_EYE"), s("SPECIAL::__blk1192.lp4.wake"),
        s("PRCSLP"), s("SUCIDE")};
}
} // namespace wwf::game

// SPECIAL.ASM: spray and sweat emitted by a wrestler's hit animations.
#include "game/palette.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/particles.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/processor_state.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace W = eq::plyr;
namespace D = eq::display;
struct {
    uint32_t reduce, disabled, opponents, glob, blood, blood_glob, sprite, palette;
    uint32_t effects, arm_offsets, arm_blood, reverse_spray, cough, spit, rolling, wake, sleeper, end;
} spray;
native::Probe blocked("CREATE_SWEAT: rejected"), made("CREATE_SWEAT: spray emitted"),
              blood("BROKEN_ARM_BLOOD: emitted"), tick("sweat: a tick"), ended("sweat: removed"),
              blood_spray_task("blood spray: direct task"), blood_drop_task("blood drop: direct task");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

bool effects_disabled(gsp_t *c)
{
    for (auto address : {spray.disabled, spray.reduce}) {
        c->r[A14] = observed(c, rd_word(c, address));
        if (c->r[A14]) return true;
    }
    return false;
}

bool create_spray_sprite(gsp_t *c)
{
    if (!call_cpp<begin_object>(c, {{A0, 0}, {A1, 0}, {A2, spray.sprite}, {A3, 0},
                                   {A4, eq::sys::DMAWNZ}, {A5, 0}, {A6, 0}, {A7, 0}})) return false;
    wr_long(c, c->r[A13] + P::SP_OBJ, c->r[A8]);
    return true;
}

void set_spray_control(gsp_t *c, uint32_t process, uint32_t sprite, uint32_t control)
{
    wr_word(c, process + P::SP_OBJCONTROL, control);
    wr_word(c, sprite + D::OCTRL, control);
}

void spray_control(gsp_t *c, uint32_t control) { set_spray_control(c, c->r[A13], c->r[A8], control); }

// Each wrestler's row has two 16.16 offsets. The horizontal offset follows the wrestler's facing.
void position_at_wrestler(gsp_t *c, uint32_t p, uint32_t owner, uint32_t offsets)
{
    const auto dx = rd_long(c, offsets), dy = rd_long(c, offsets + 32);
    const auto x = rd_long(c, owner + W::OBJ_XPOS);
    const bool flip = rd_word(c, owner + W::OBJ_CONTROL) & D::M_FLIPH;
    wr_long(c, p + P::SP_OBJ_XPOS, flip ? x - dx : x + dx);
    wr_long(c, p + P::SP_OBJ_YPOS, rd_long(c, owner + W::OBJ_YPOS) - dy);
    wr_long(c, p + P::SP_OBJ_ZPOS, rd_long(c, owner + W::OBJ_ZPOS) - 2);
}

void position_at_wrestler(gsp_t *c)
{
    position_at_wrestler(c, c->r[A13], c->r[A11], c->r[A7]);
    c->r[A7] += 64;
}

void set_spray_motion(gsp_t *c, uint32_t p)
{
    wr_long(c, p + P::SP_SHADOW_OBJ, 0);
    wr_long(c, p + P::SP_OBJ_ZVEL, particle_random(c, 2u << 16) - (1u << 16));
    wr_long(c, p + P::SP_GRAVITY, 0x200);
    wr_word(c, p + P::SP_DIE, 0);
    wr_word(c, p + P::SP_LIFESPAN, 60);
}

int start_spray_animation(gsp_t *c, bool normal)
{
    set_spray_motion(c, c->r[A13]);
    auto animation = rd_long(c, c->r[A9]);
    if (normal && animation == spray.cough) {
        const auto rolling = rd_word(c, spray.rolling);
        c->r[A14] = gsp_srl(c, rolling, 1);
        if (rolling & 1) animation = spray.spit;
    }
    if (!call_cpp<change_particle_animation>(c, {{A0, animation}})) return 1;
    return sleep(c, spray.sleeper, 2, spray.wake);
}

int automatic_sweat(gsp_t *c)
{
    if (effects_disabled(c)) {
        native::hit(blocked);
        return die(c, spray.end);
    }
    native::hit(made);
    const auto owner = c->r[A11], p = c->r[A13];
    const auto count = particle_random(c, 2) + 1;
    c->r[A14] = rd_word(c, spray.opponents);
    c->r[A9] = count + (static_cast<int32_t>(c->r[A14]) <= 2);
    do {
        if (!create(c, eq::game::DEBRIS_PID, spray.glob)) return 1;
    } while (--c->r[A9]);
    push_word(c, c->r[A8]);
    if (!create_spray_sprite(c)) return 1;
    const auto arguments = pop_word(c);
    c->r[A9] = spray.effects + rd_word(c, arguments);
    c->r[A10] = 64 * rd_word(c, owner + W::WRESTLERNUM);
    c->r[A7] = rd_long(c, c->r[A9] + 32) + c->r[A10];
    const auto control = rd_word(c, owner + W::OBJ_CONTROL);
    const bool reverse = rd_long(c, c->r[A9]) == spray.reverse_spray;
    // SPRAYB toggles facing on the full control word. The other sprays inherit only the flip bit.
    const auto sprite_control = eq::sys::DMAWNZ | (reverse ? control ^ D::M_FLIPH : control & D::M_FLIPH);
    spray_control(c, sprite_control);
    const auto vx = reverse ? ((sprite_control & D::M_FLIPH) ? 0xfffd0000u : 0x30000u) : 0u;
    wr_long(c, p + P::SP_OBJ_XVEL, vx);
    wr_long(c, p + P::SP_OBJ_YVEL, 0);
    position_at_wrestler(c);
    return start_spray_animation(c, !reverse);
}

int request_sweat(gsp_t *c)
{
    c->r[A14] = rd_word(c, spray.opponents);
    if (!gsp_sub(c, c->r[A14], 3, 0)) {
        native::hit(blocked);
        return die(c, spray.end);
    }
    c->r[A0] = observed(c, rd_word(c, c->r[A8] + 16));
    if (!roll_chance(c, c->r[A0])) {
        native::hit(blocked);
        return die(c, spray.end);
    }
    return automatic_sweat(c);
}

std::optional<uint32_t> create_blood_sprite(gsp_t *c, uint32_t process, unsigned saved_words)
{
    const auto sprite = create_foreground_sprite(c, process, {spray.sprite, eq::sys::DMAWNZ, 0, 0, 0, 0, 0, 0},
                                                 kGspBack, saved_words + 1);
    if (!sprite) return std::nullopt;
    wr_long(c, process + P::SP_OBJ, *sprite);
    wr_word(c, *sprite + D::OPAL, load_palette_color(c, spray.palette, saved_words + 1));
    return sprite;
}

int start_arm_spray_task(gsp_t *c, ProcessTask task)
{
    native::hit(blood_spray_task);
    const auto p = task.slot, owner = task.locals.a11;
    const auto sprite = create_blood_sprite(c, p, 1);
    if (!sprite) return 1;
    const auto control = rd_word(c, *sprite + D::OCTRL) | task.locals.a9;
    set_spray_control(c, p, *sprite, control);
    wr_long(c, p + P::SP_OBJ_XVEL, control & D::M_FLIPH ? 0xffff8000u : 0x8000u);
    const auto offset = 64 * rd_word(c, owner + W::WRESTLERNUM);
    position_at_wrestler(c, p, owner, spray.arm_offsets + offset);
    wr_long(c, p + P::SP_OBJ_YVEL, 0x40000);
    set_spray_motion(c, p);
    if (!start_particle_frames(c, p, rd_long(c, spray.arm_blood))) return 1;
    task.locals.a8 = *sprite;
    task.locals.a9 = spray.arm_blood;
    task.locals.a10 = offset;
    return sleep_task(c, spray.sleeper, 2, spray.wake, task.locals);
}

int start_arm_spray(gsp_t *c)
{
    if (uses_particle_task_state(c)) return start_arm_spray_task(c, read_process_task(c));
    const auto p = c->r[A13], owner = c->r[A11];
    push_word(c, c->r[A9]);
    if (!create_spray_sprite(c)) return 1;
    const auto color = load_palette_color(c, spray.palette);
    wr_word(c, c->r[A8] + D::OPAL, color);
    c->r[A10] = 64 * rd_word(c, owner + W::WRESTLERNUM);
    c->r[A7] = spray.arm_offsets + c->r[A10];
    const auto control = rd_word(c, c->r[A8] + D::OCTRL) | pop_word(c);
    spray_control(c, control);
    wr_long(c, p + P::SP_OBJ_XVEL, control & D::M_FLIPH ? 0xffff8000u : 0x8000u);
    position_at_wrestler(c);
    wr_long(c, p + P::SP_OBJ_YVEL, 0x40000);
    c->r[A9] = spray.arm_blood;
    return start_spray_animation(c, false);
}

bool update_spray_task(gsp_t *c, uint32_t process)
{
    advance_particle_motion(c, process);
    place_foreground_particle(c, process);
    return advance_particle_frames(c, process);
}

int finish_spray_tick(gsp_t *c, ProcessTask task, uint32_t ticks, uint32_t wake, native::Probe &finished)
{
    const auto sprite = rd_long(c, task.slot + P::SP_OBJ);
    if (!rd_word(c, task.slot + P::SP_DIE)) {
        task.locals.a8 = sprite;
        return sleep_task(c, spray.sleeper, ticks, wake, task.locals);
    }
    native::hit(finished);
    if (!remove_foreground_object(c, sprite)) return 1;
    return die(c, spray.end);
}

int wake_spray(gsp_t *c)
{
    native::hit(tick);
    if (uses_particle_task_state(c)) {
        const auto task = read_process_task(c);
        if (!update_spray_task(c, task.slot)) return 1;
        return finish_spray_tick(c, task, 2, spray.wake, ended);
    }
    advance_particle(c);
    place_particle(c);
    if (!call_cpp<animate_particle>(c)) return 1;
    const auto p = c->r[A13];
    c->r[A0] = observed(c, rd_word(c, p + P::SP_DIE));
    if (!c->r[A0]) return sleep(c, spray.sleeper, 2, spray.wake);
    native::hit(ended);
    if (!remove_foreground_object(c, rd_long(c, p + P::SP_OBJ))) return 1;
    return die(c, spray.end);
}
struct {
    uint32_t spinning, spin_offsets, animations, splash_a, splash_b, wake;
} drops;
native::Probe glob_tick("glob_loop: a tick"), splash("glob_loop: on the ground: splash"),
              dry("glob_loop: removed"), spin("SPIN_SWEAT: spawn");

int spin_sweat(gsp_t *c)
{
    if (effects_disabled(c)) return die(c, spray.end);
    c->r[A9] = observed(c, rd_word(c, c->r[A8] + 16));
    if (c->r[A9]) {
        native::hit(spin);
        do {
            if (!create(c, eq::game::DEBRIS_PID, drops.spinning)) return 1;
        } while (--c->r[A9]);
    }
    return die(c, spray.end);
}

int launch_glob(gsp_t *c)
{
    const auto p = c->r[A13], owner = c->r[A11];
    // The source enters with status pushed. It remains on the stack for both random draws.
    draw_signed_random(c, 3u << 16);
    wr_long(c, p + P::SP_OBJ_YVEL, c->r[A0] + (6u << 16));
    wr_long(c, p + P::SP_GRAVITY, eq::game::GRAVITY);
    wr_long(c, p + P::SP_GROUND_Y, rd_word(c, owner + W::GROUND_Y) << 16);
    wr_word(c, p + P::SP_DIE, 0);
    wr_word(c, p + P::SP_LIFESPAN, 60);
    c->r[A8] = rd_long(c, p + P::SP_OBJ);
    const auto style = particle_random(c, 11);
    const auto status = pop_word(c);
    set_status(c, status);
    c->r[A0] = rd_long(c, gsp_add(c, drops.animations, style * 64 + ((status >> 31) ? 0 : 32), 0));
    if (!call_cpp<change_particle_animation>(c)) return 1;
    return sleep(c, spray.sleeper, 1, drops.wake);
}

enum class Drop { sweat, blood, spin };

int start_blood_drop_task(gsp_t *c, ProcessTask task)
{
    native::hit(blood_drop_task);
    const auto p = task.slot, owner = task.locals.a11;
    const auto sprite = create_blood_sprite(c, p, 0);
    if (!sprite) return 1;
    const auto control = rd_word(c, owner + W::OBJ_CONTROL);
    const bool flip = (control & D::M_FLIPH) != 0;
    set_spray_control(c, p, *sprite, eq::sys::DMAWNZ | (control & D::M_FLIPH));
    const auto offset = 64 * rd_word(c, owner + W::WRESTLERNUM);
    const auto row = spray.arm_offsets + offset;
    const auto dx = rd_long(c, row), dy = rd_long(c, row + 32), x = rd_long(c, owner + W::OBJ_XPOS);
    wr_long(c, p + P::SP_OBJ_XPOS, flip ? x - dx : x + dx);
    wr_long(c, p + P::SP_OBJ_YPOS, rd_long(c, owner + W::OBJ_YPOS) - dy);
    wr_long(c, p + P::SP_OBJ_ZPOS, rd_long(c, owner + W::OBJ_ZPOS));
    wr_long(c, p + P::SP_SHADOW_OBJ, 0);

    // The original holds its facing status while making all four random draws.
    wr_long(c, p + P::SP_OBJ_XVEL, draw_zero_to(c, 4u << 16, 64) - (2u << 16));
    wr_long(c, p + P::SP_OBJ_ZVEL, draw_signed_random(c, 2u << 16, 64));
    wr_long(c, p + P::SP_OBJ_YVEL, draw_signed_random(c, 3u << 16, 64) + (6u << 16));
    wr_long(c, p + P::SP_GRAVITY, eq::game::GRAVITY);
    wr_long(c, p + P::SP_GROUND_Y, rd_word(c, owner + W::GROUND_Y) << 16);
    wr_word(c, p + P::SP_DIE, 0);
    wr_word(c, p + P::SP_LIFESPAN, 60);
    const auto style = draw_zero_to(c, 11, 64);
    const auto animation = rd_long(c, drops.animations + style * 64 + (control & 0x8000u ? 0 : 32));
    if (!start_particle_frames(c, p, animation)) return 1;
    task.locals.a8 = *sprite;
    task.locals.a10 = offset;
    return sleep_task(c, spray.sleeper, 1, drops.wake, task.locals);
}

template<Drop kind>
int start_glob(gsp_t *c)
{
    if constexpr (kind == Drop::blood) {
        if (uses_particle_task_state(c)) return start_blood_drop_task(c, read_process_task(c));
    }
    const auto p = c->r[A13], owner = c->r[A11];
    if constexpr (kind != Drop::blood) {
        wr_long(c, p + P::PROC_ORIGIN, kind == Drop::spin ? drops.spinning : spray.glob);
        push_word(c, c->r[A8]);
    }
    if (!create_spray_sprite(c)) return 1;
    const auto sprite = c->r[A8];
    if constexpr (kind == Drop::blood) {
        const auto color = load_palette_color(c, spray.palette);
        wr_word(c, sprite + D::OPAL, color);
    }
    const auto control = rd_word(c, owner + W::OBJ_CONTROL);
    const bool flip = (control & D::M_FLIPH) != 0;
    if constexpr (kind == Drop::spin) {
        wr_word(c, p + P::SP_OBJCONTROL, rd_word(c, sprite + D::OCTRL));
        const auto arguments = pop_word(c);
        c->r[A7] = drops.spin_offsets + 128 * rd_word(c, arguments);
        const auto dx = rd_long(c, c->r[A7]), x = rd_long(c, owner + W::OBJ_XPOS);
        wr_long(c, p + P::SP_OBJ_XPOS, flip ? x + dx : x - dx);
        // SPECIAL saves the sign of the wrestler's X coordinate here.
        c->r[A0] = observed(c, x);
        push_word(c, status(c));
        wr_long(c, p + P::SP_OBJ_ZPOS, rd_long(c, owner + W::OBJ_ZPOS) + rd_long(c, c->r[A7] + 32));
        wr_long(c, p + P::SP_OBJ_YPOS, rd_long(c, owner + W::OBJ_YPOS) + (64u << 16));
        const auto speed = rd_long(c, c->r[A7] + 64);
        c->r[A1] = flip ? speed : 0u - speed;
        c->r[A7] += 128;
        // The assembly reads a fourth value into A0 but writes A1 to both velocity fields.
        wr_long(c, p + P::SP_OBJ_XVEL, c->r[A1]);
        wr_long(c, p + P::SP_OBJ_ZVEL, c->r[A1]);
    } else {
        spray_control(c, eq::sys::DMAWNZ | (control & D::M_FLIPH));
        c->r[A10] = rd_word(c, owner + W::WRESTLERNUM) * 64;
        if constexpr (kind == Drop::sweat) {
            const auto arguments = pop_word(c);
            c->r[A9] = spray.effects + rd_word(c, arguments);
            c->r[A7] = rd_long(c, c->r[A9] + 32) + c->r[A10];
        } else {
            c->r[A7] = spray.arm_offsets + c->r[A10];
        }
        const auto dx = rd_long(c, c->r[A7]), dy = rd_long(c, c->r[A7] + 32);
        c->r[A7] += 64;
        const auto x = rd_long(c, owner + W::OBJ_XPOS);
        wr_long(c, p + P::SP_OBJ_XPOS, flip ? x - dx : x + dx);
        wr_long(c, p + P::SP_OBJ_YPOS, rd_long(c, owner + W::OBJ_YPOS) - dy);
        wr_long(c, p + P::SP_OBJ_ZPOS, rd_long(c, owner + W::OBJ_ZPOS));
        // The facing test preserves N from the signed control word for blood drops.
        observed(c, control);
        c->z = !flip;
        push_word(c, status(c));
        const auto random_x = particle_random(c, 4u << 16);
        uint32_t vx;
        if constexpr (kind == Drop::sweat) {
            set_status(c, pop_word(c));
            const auto speed = random_x + (1u << 16);
            vx = observed(c, flip ? speed : 0u - speed);
            push_word(c, status(c));
        } else {
            vx = random_x - (2u << 16);
        }
        wr_long(c, p + P::SP_OBJ_XVEL, vx);
        draw_signed_random(c, 2u << 16);
        wr_long(c, p + P::SP_OBJ_ZVEL, c->r[A0]);
    }
    wr_long(c, p + P::SP_SHADOW_OBJ, 0);
    return launch_glob(c);
}

int wake_glob(gsp_t *c)
{
    native::hit(glob_tick);
    if (uses_particle_task_state(c)) {
        const auto task = read_process_task(c);
        const auto p = task.slot;
        if (!update_spray_task(c, p)) return 1;
        if (rd_long(c, p + P::SP_OBJ_YVEL) &&
            static_cast<int32_t>(rd_word(c, p + P::SP_OBJ_YPOSINT)) <= static_cast<int32_t>(rd_word(c, p + P::SP_GROUND_Y + 16))) {
            native::hit(splash);
            const auto floor = rd_word(c, p + P::SP_GROUND_Y + 16);
            wr_long(c, p + P::SP_OBJ_YPOS, floor << 16);
            for (auto field : {P::SP_OBJ_YVEL, P::SP_OBJ_XVEL, P::SP_OBJ_ZVEL, P::SP_GRAVITY}) wr_long(c, p + field, 0);
            const auto animation = (rd_word(c, spray.rolling) & 1) ? drops.splash_b : drops.splash_a;
            if (!start_particle_frames(c, p, animation)) return 1;
        }
        return finish_spray_tick(c, task, 1, drops.wake, dry);
    }
    const auto p = c->r[A13];
    advance_particle(c);
    place_particle(c);
    if (!call_cpp<animate_particle>(c)) return 1;
    c->r[A0] = observed(c, rd_long(c, p + P::SP_OBJ_YVEL));
    if (c->r[A0]) {
        c->r[A0] = rd_word(c, p + P::SP_OBJ_YPOSINT);
        c->r[A1] = rd_word(c, p + P::SP_GROUND_Y + 16);
        gsp_sub(c, c->r[A0], c->r[A1], 0);
        if (static_cast<int32_t>(c->r[A0]) <= static_cast<int32_t>(c->r[A1])) {
            native::hit(splash);
            c->r[A1] <<= 16;
            wr_long(c, p + P::SP_OBJ_YPOS, c->r[A1]);
            for (auto field : {P::SP_OBJ_YVEL, P::SP_OBJ_XVEL, P::SP_OBJ_ZVEL, P::SP_GRAVITY})
                wr_long(c, p + field, 0);
            const auto rolling = rd_word(c, spray.rolling);
            c->r[A14] = gsp_srl(c, rolling, 1);
            if (!call_cpp<change_particle_animation>(c, {{A0, (rolling & 1) ? drops.splash_b : drops.splash_a}})) return 1;
        }
    }
    c->r[A0] = observed(c, rd_word(c, p + P::SP_DIE));
    if (!c->r[A0]) return sleep(c, spray.sleeper, 1, drops.wake);
    native::hit(dry);
    if (!remove_foreground_object(c, rd_long(c, p + P::SP_OBJ))) return 1;
    return die(c, spray.end);
}
} // namespace

bool broken_arm_blood(gsp_t *c)
{
    if (effects_disabled(c)) return true;
    native::hit(blood);
    c->r[A11] = rd_long(c, c->r[A13] + W::WHOIHIT);
    for (uint32_t facing : {D::M_FLIPH, 0u}) {
        c->r[A9] = facing;
        if (!create(c, eq::game::DEBRIS_PID, spray.blood)) return false;
    }
    c->r[A9] = particle_random(c, 2) + 2;
    do {
        if (!create(c, eq::game::DEBRIS_PID, spray.blood_glob)) return false;
    } while (--c->r[A9]);
    return true;
}

std::optional<bool> try_animation_blood(gsp_t *c, const AnimationParticleCall &call)
{
    // Two sprays plus up to four drops. Check before any writes or random draws
    // so the old exhaustion path still sees the complete request.
    if (!can_spawn_processes(c, spray.blood, 6)) return std::nullopt;
    if (effects_disabled(c)) {
        c->r[A0] = call.callback_address;
        return true;
    }
    native::hit(blood);
    auto parent = call.parent;
    const auto recipient = rd_long(c, parent.slot + W::WHOIHIT);
    parent.locals.a11 = recipient;
    for (uint32_t facing : {D::M_FLIPH, 0u}) {
        parent.locals.a9 = facing;
        if (!spawn_animation_particle(c, parent, spray.blood)) return false;
    }
    // ANI_CODE held its saved track and callback return below the animation's caller.
    for (auto count = draw_zero_to(c, 2, (call.omitted_frames + 3) * 32) + 2; count; --count) {
        parent.locals.a9 = count;
        if (!spawn_animation_particle(c, parent, spray.blood_glob)) return false;
    }
    c->r[A9] = 0;
    c->r[A11] = recipient;
    return true;
}

void bind_sweat(const Symbols &s)
{
    bind_random(s);
    bind_palette_allocation(s);
    spray = {s("reduce_bog"), s("no_debris"), s("NUM_OPPS"), s("GLOB_SWEAT"),
             s("DO_BLOOD_1"), s("GLOB_BLOOD"), s("SPITUP01"), s("SPITPUS_P"),
             s("WHICH_SWEAT"), s("ARM_TBL"), s("ARM_BLOOD"), s("SPRAYB"), s("COUGH"), s("SPITAN"),
             s("ROLLING_COUNT"), s("SPECIAL::__blk1166.lp2.wake"), s("PRCSLP"), s("SUCIDE")};
}

bool register_particle_sweat(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sweat(s);
    drops = {s("SPECIAL_GLOB_SWEAT"), s("SPIN_SWEAT_ORIG"), s("WHICH_GLOB"), s("SPLASH_A"), s("SPLASH_B"),
             s("SPECIAL::glob_loop.wake")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("SPIN_SWEAT"), spin_sweat}, {drops.spinning, start_glob<Drop::spin>}, {spray.glob, start_glob<Drop::sweat>},
        {spray.blood_glob, start_glob<Drop::blood>}, {drops.wake, wake_glob},
        {s("BROKEN_ARM_BLOOD"), [](gsp_t *c){ return broken_arm_blood(c) ? returns(c) : 1; }},
        {spray.blood, start_arm_spray}, {s("CREATE_SWEAT"), request_sweat}, {s("AUTOMATIC_SWEAT"), automatic_sweat},
        {spray.wake, wake_spray}
    };
    if (!error.empty()) return false;
    for (auto [addr, fn] : entries) if (!register_native_entry(addr, fn, "SPECIAL: sweat spray")) {
        error = "cannot register sweat spray";
        return false;
    }
    return true;
}
} // namespace wwf::game

// SPECIAL.ASM: hit reactions scatter fragments with their own motion, animation and shadows.
#include "game/fighter_motion.h"
#include "game/sound_effects.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/particles.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace W = eq::plyr;
namespace db {
// Bit offsets of the debris descriptor in SPECIAL.ASM.
constexpr uint32_t loops = 0, per_batch = 16, pause = 32;
constexpr uint32_t rx = 48, ry = 64, rz = 80, vx = 96, vy = 128, vz = 160;
constexpr uint32_t rvx = 192, rvy = 224, rvz = 256, gravity = 288, life = 320, random_life = 336;
}
struct {
    uint32_t count, sound_table, presets, art, taker_pin, child, wake, sleeper, end;
    uint32_t bounce, bat_bounce, child_wake;
} debris;
native::Probe rejected("react_debris: chance rejected"), crowded("react_debris: at capacity"),
              batch("react_debris: emitted a batch"), bat("react_debris: pin bats");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

bool emit_fragment(gsp_t *c)
{
    const auto parent = c->r[A13], wrestler = c->r[A11];
    push_word(c, c->r[A0]);
    auto index = 32 * particle_random(c, 7);
    const auto character = fighter_word(c, wrestler, FighterWord::character);
    c->r[A14] = character;
    if (character == 2) {
        c->r[A1] = rd_long(c, wrestler + W::ANIBASE);
        if (c->r[A1] == debris.taker_pin) {
            native::hit(bat);
            for (auto reg : {A1,A2,A3,A4,A5,A6,A7,A8,A9,A10,A14}) push_word(c, c->r[reg]);
            if (!call_cpp<play_sound_effect>(c, {{A0, 0xcf}})) return false;
            for (auto reg : {A14,A10,A9,A8,A7,A6,A5,A4,A3,A2,A1}) c->r[reg] = pop_word(c);
            index = 8 * 32;
        }
    }
    c->r[A14] = rd_long(c, debris.art + 32 * character);
    c->r[A0] = gsp_add(c, c->r[A14], index, 0);
    wr_long(c, parent + eq::mproc::PDATA, rd_long(c, c->r[A0]));
    if (!create(c, eq::game::DEBRIS_PID, debris.child)) return false;
    wr_long(c, c->r[A0] + P::SP_ANIMPTR, rd_long(c, parent + eq::mproc::PDATA));
    c->r[A0] = observed(c, pop_word(c));
    return true;
}

int release_debris_slot(gsp_t *c)
{
    c->r[A14] = gsp_sub(c, rd_word(c, debris.count), 1, 0);
    wr_word(c, debris.count, c->r[A14]);
    return die(c, debris.end);
}

int emit_batches(gsp_t *c)
{
    do {
        native::hit(batch);
        c->r[A0] = rd_word(c, c->r[A10] + db::per_batch);
        do {
            if (!emit_fragment(c)) return 1;
        } while (--c->r[A0]);
        const auto delay = observed(c, rd_word(c, c->r[A10] + db::pause));
        if (delay) return sleep(c, debris.sleeper, delay, debris.wake);
    } while (--c->r[A9]);
    return release_debris_slot(c);
}

bool reserve_debris_slot(gsp_t *c)
{
    c->r[A14] = rd_word(c, debris.count);
    gsp_sub(c, c->r[A14], eq::game::DEBRIS_MAX, 0);
    if (static_cast<int32_t>(c->r[A14]) >= static_cast<int32_t>(eq::game::DEBRIS_MAX)) return false;
    wr_word(c, debris.count, c->r[A14] + 1);
    return true;
}

int start_debris(gsp_t *c)
{
    c->r[A0] = observed(c, rd_word(c, c->r[A8]));
    if (!roll_chance(c, c->r[A0])) {
        native::hit(rejected);
        return die(c, debris.end);
    }
    if (!reserve_debris_slot(c)) {
        native::hit(crowded);
        return die(c, debris.end);
    }
    const auto character = fighter_word(c, c->r[A11], FighterWord::character);
    c->r[A10] = rd_long(c, debris.sound_table + 32 * character);
    c->r[A0] = observed(c, rd_word(c, c->r[A10]));
    c->r[A10] += 16;
    if (c->r[A0]) {
        c->r[A10] += particle_random(c, c->r[A0]) * 16;
        c->r[A0] = observed(c, rd_word(c, c->r[A10]));
        if (c->r[A0] && !call_cpp<play_sound_effect>(c)) return 1;
    }
    c->r[A10] = rd_long(c, debris.presets + 32 * rd_word(c, c->r[A8] + 16));
    c->r[A8] += 32;
    c->r[A9] = rd_word(c, c->r[A10] + db::loops);
    return emit_batches(c);
}

int resume_debris(gsp_t *c) { return --c->r[A9] ? emit_batches(c) : release_debris_slot(c); }
native::Probe floating("react_debris2: a tick"), landed("react_debris2: bat reaches the ground"),
              discarded("react_debris2: removed sprites"), expired("react_debris2: lifetime ended");

void stop_bat_at_ground(gsp_t *c)
{
    const auto p = c->r[A13];
    c->r[A0] = observed(c, rd_long(c, p + P::SP_OBJ_YVEL));
    if (static_cast<int32_t>(c->r[A0]) > 0) return;
    c->r[A1] = rd_long(c, p + P::SP_OBJ_YPOS);
    c->r[A14] = rd_long(c, p + P::SP_GROUND_Y);
    gsp_sub(c, c->r[A14], c->r[A1], 0);
    if (static_cast<int32_t>(c->r[A14]) <= static_cast<int32_t>(c->r[A1])) return;
    native::hit(landed);
    wr_long(c, p + P::SP_OBJ_YPOS, c->r[A14]);
    c->r[A0] = 0;
    c->z = 1;
    wr_long(c, p + P::SP_OBJ_YVEL, 0);
}

int move_fragment(gsp_t *c)
{
    native::hit(floating);
    advance_particle(c);
    c->r[A0] = observed(c, rd_long(c, c->r[A13] + P::SP_HITGND_CODE));
    if (c->r[A0] == debris.bounce) bounce_particle(c);
    else if (c->r[A0] == debris.bat_bounce) stop_bat_at_ground(c);
    else if (!call(c, c->r[A0])) return 1;
    place_particle_with_shadow(c);
    return sleep(c, debris.sleeper, observed(c, 1), debris.child_wake);
}

int finish_fragment(gsp_t *c)
{
    native::hit(discarded);
    const auto proc = c->r[A13];
    for (auto field : {P::SP_OBJ, P::SP_SHADOW_OBJ}) {
        const auto object = observed(c, rd_long(c, proc + field));
        if (!remove_foreground_object(c, object)) return 1;
    }
    return release_debris_slot(c);
}

int wake_fragment(gsp_t *c)
{
    if (!call_cpp<animate_particle>(c)) return 1;
    const auto proc = c->r[A13];
    c->r[A0] = gsp_sub(c, rd_word(c, proc + P::SP_LIFESPAN), 1, 0);
    if (!c->r[A0]) {
        native::hit(expired);
        return finish_fragment(c);
    }
    wr_word(c, proc + P::SP_LIFESPAN, c->r[A0]);
    c->r[A0] = observed(c, rd_word(c, proc + P::SP_DIE));
    return c->r[A0] ? finish_fragment(c) : move_fragment(c);
}

// RNDRNGS is skipped for zero ranges. Both call count and order feed the shared random state.
void random_delta(gsp_t *c, uint32_t range)
{
    c->r[A0] = observed(c, range);
    if (range) draw_signed_random(c, range);
}

int start_fragment(gsp_t *c)
{
    const auto proc = c->r[A13], owner = c->r[A11], row = c->r[A10], offsets = c->r[A8];
    if (!reserve_debris_slot(c)) return finish_fragment(c);
    wr_long(c, proc + P::SP_WRESPROC, owner);
    wr_word(c, proc + P::SP_PLYR_SIDE, fighter_word(c, owner, FighterWord::team));
    const bool flip = (rd_word(c, owner + W::OBJ_CONTROL) & eq::display::M_FLIPH) != 0;
    struct Axis { uint32_t range, offset, position, target; };
    for (const auto axis : {Axis{db::rx, 0, W::OBJ_XPOSINT, P::SP_OBJ_XPOS},
                            Axis{db::ry, 16, W::OBJ_YPOSINT, P::SP_OBJ_YPOS},
                            Axis{db::rz, 32, W::OBJ_ZPOSINT, P::SP_OBJ_ZPOS}}) {
        random_delta(c, rd_word(c, row + axis.range));
        c->r[A1] = rd_word(c, offsets + axis.offset) + c->r[A0];
        if (axis.target == P::SP_OBJ_XPOS && flip) c->r[A1] = 0u - c->r[A1];
        wr_long(c, proc + axis.target, (rd_word(c, owner + axis.position) + c->r[A1]) << 16);
    }
    wr_word(c, proc + P::SP_INRING, fighter_word(c, owner, FighterWord::ring_level));
    wr_long(c, proc + P::SP_GROUND_Y, fighter_word(c, owner, FighterWord::ground_height) << 16);
    wr_long(c, proc + P::SP_SHADOW_OBJ, 0);
    wr_long(c, proc + P::SP_GRAVITY, rd_long(c, row + db::gravity));
    if (!call_cpp<create_particle_object>(c) || !call_cpp<create_particle_shadow>(c)) return 1;
    c->r[A8] = rd_long(c, proc + P::SP_OBJ);
    struct Velocity { uint32_t range, initial, target; };
    for (const auto axis : {Velocity{db::rvx, db::vx, P::SP_OBJ_XVEL}, Velocity{db::rvz, db::vz, P::SP_OBJ_ZVEL},
                            Velocity{db::rvy, db::vy, P::SP_OBJ_YVEL}}) {
        random_delta(c, rd_long(c, row + axis.range));
        c->r[A1] = rd_long(c, row + axis.initial) + c->r[A0];
        if (axis.target == P::SP_OBJ_XVEL && flip) c->r[A1] = 0u - c->r[A1];
        wr_long(c, proc + axis.target, c->r[A1]);
    }
    wr_long(c, proc + P::SP_HITGND_CODE, debris.bounce);
    wr_word(c, proc + P::SP_DIE, 0);
    random_delta(c, rd_word(c, row + db::random_life));
    c->r[A1] = gsp_add(c, rd_word(c, row + db::life), c->r[A0], 0);
    wr_word(c, proc + P::SP_LIFESPAN, c->r[A1]);
    if (!call_cpp<change_particle_animation>(c, {{A0, rd_long(c, proc + P::SP_ANIMPTR)}})) return 1;
    return move_fragment(c);
}
} // namespace

bool register_particle_debris(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_process_lists(s);
    bind_random(s);
    debris = {s("debris_count"), s("WHICH_DEBRIS_SOUND"), s("__blk1089#debris_table"),
              s("debris_anims"), s("und_4_pin2_anim"), s("react_debris2"), s("__blk1089#skp"), s("PRCSLP"), s("SUCIDE"),
              s("sp_standard_bounce"), s("__blk703#bat_bounce"), s("SPECIAL::__blk1116.lp.wake")};
    const auto start = s("react_debris");
    if (!error.empty()) return false;
    if (!register_native_entry(start, start_debris, "react_debris") ||
        !register_native_entry(debris.wake, resume_debris, "react_debris wake") ||
        !register_native_entry(debris.child, start_fragment, "react_debris2") ||
        !register_native_entry(debris.child_wake, wake_fragment, "react_debris2 wake") ||
        !register_native_entry(debris.bat_bounce, [](gsp_t *c){ stop_bat_at_ground(c); return returns(c); }, "bat_bounce")) {
        error = "cannot register debris processes";
        return false;
    }
    return true;
}
} // namespace wwf::game

// FINISEQ.ASM: the Undertaker's coffin finish - the mat opening over the hole, the coffin rising, opening,
// hovering, closing on the beaten wrestler and sinking, the puffs of smoke, the tombstone; and the animation code
// that drives the beaten wrestler (raised, pushed in, made to disappear) and the state flags between them.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/coffin_finish.h"
#include "game/sound_port.h"
#include "game/sound_effects.h"
#include "game/game.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace P = eq::plyr;
constexpr uint32_t kHoleX = 1250, kHoleY = 197, kMatBackZ = (eq::ring::RING_Z_CENTER + 20) | 0x1000,
                   kMatFrontZ = kMatBackZ + 27, kCoffinBackZ = kMatBackZ + 28, kCoffinFrontZ = kCoffinBackZ + 2,
                   kDoorCloseZ = kCoffinFrontZ + 2, kWrestlerZ = kCoffinBackZ & 0xFFF, kPuffZ = kMatFrontZ + 1,
                   kCoffinStep = 4, kPuffs = 25, kMoveTicks = 16;
constexpr uint32_t kData = eq::mproc::PDATA;  // the process's own words (*a13(256...))

struct {
    uint32_t prcslp, sucide, puffs, close_door, close_floor, finish, guy_up, guy_in, dead,
        mat_anim, mat_anim2, cof_anim1, cof_anim2, stone, matcof_a, matcof_b, coffin01, coffin02, coffin05, coffin6a,
        puff_process, coffin_process, hover_process, raise_anim, push_anim, disappear,
        stand_table, dizzy_table, wakes[19];
} a;
enum Wake {
    W_PUFF_START, W_PUFF, W_RISE, W_MAT, W_MAT_OPEN, W_FLOOR_WAIT, W_FLOOR_CLOSE, W_MAT_CLOSE, W_MAT_GONE,
    W_STONE_FIRST, W_STONE, W_COFFIN_UP, W_DOOR_OPEN, W_CLOSE_WAIT, W_DOOR_CLOSE, W_SHAKE, W_SINK, W_HOVER, W_RAISE
};

native::Probe puff("ltl_exp"), rise("und_coffin_up"), floor_closed("und_coffin_up: floor closed"),
    stone_up("und_coffin_up: tombstone up"), coffin("do_up_coffin"), door_open("do_up_coffin: door open"),
    door_closing("do_up_coffin: door closing"), front_off("do_up_coffin: front piece off"),
    sunk("do_up_coffin: sunk"), hover("hover_coffin: turn"), hover_down("hover_coffin: back down"),
    status_set("FINISEQ: status set"), rolled("check_roll: rolled down"), raised("raise_dead"),
    pushed("push_to_coffin"), speeds("set_speeds"), speeds_front("set_speeds: kept in front"),
    vanished("make_wres_disappear: gone");

uint32_t ld(gsp_t *c, uint32_t at) { return load_field(c, at, 1); }
void st(gsp_t *c, uint32_t at, uint32_t v) { store_field(c, at, 1, v); }

uint32_t random_below(gsp_t *c, uint32_t range)
{
    return draw_zero_to(c, range);
}

int nap(gsp_t *c, uint32_t ticks, Wake wake)
{
    return sleep(c, a.prcslp, ticks, a.wakes[wake]);
}

// BEGINOBJ of a coffin piece: image a2 at [x,0] / [y,0], z, 3D, CLSFRWK.
bool piece(gsp_t *c, uint32_t x, uint32_t y, uint32_t image, uint32_t z)
{
    return call_cpp<begin_object>(c, {{A0, x}, {A1, y}, {A2, image}, {A3, z}, {A4, eq::sys::DMAWNZ | D::M_3D},
                                      {A5, eq::game::CLSFRWK}, {A6, 0}, {A7, 0}});
}

// The image a0 for a8 with its control word (obj_aniq).
bool image(gsp_t *c)
{
    c->r[A1] = rd_word(c, c->r[A8] + D::OCTRL);
    const Frame f(c);
    return quick_animate_object(c);
}

bool delete_a8(gsp_t *c)
{
    const Frame f(c);
    return delete_object(c, c->r[A8]);
}

bool sound(gsp_t *c, uint32_t id)
{
    return call_cpp<play_sound_effect>(c, {{A0, id}});
}

bool puffs(gsp_t *c, uint32_t count)
{
    for (c->r[A9] = count; c->r[A9]; --c->r[A9])
        if (!create(c, 0, a.puff_process)) return false;
    return true;
}

// ltl_exp (a process): after up to 11 ticks a little puff of smoke at random above the hole, rising.
int puff_start(gsp_t *c)
{
    native::hit(puff);
    return nap(c, gsp_add(c, random_below(c, 10), 1, 0), W_PUFF_START);
}
int puff_made(gsp_t *c)
{
    auto &r = c->r;
    const auto data = r[A13] + kData;
    wr_word(c, data, gsp_add(c, gsp_sub(c, random_below(c, 80), 40, 0), kHoleX, 0));
    wr_word(c, data + 16, gsp_add(c, gsp_sub(c, random_below(c, 30), 25, 0), kHoleY, 0));
    wr_word(c, data + 32, gsp_add(c, random_below(c, 10), kPuffZ, 0));
    wr_word(c, data + 48, gsp_add(c, random_below(c, 7), 2, 0));
    r[A9] = ld(c, a.puffs + (random_below(c, 1) << 5));
    r[A2] = ld(c, r[A9]);
    r[A9] += 32;
    if (!call_cpp<begin_object>(c, {{A0, rd_word(c, data) << 16}, {A1, rd_word(c, data + 16) << 16},
                                    {A3, rd_word(c, data + 32)}, {A4, eq::sys::DMAWNZ | D::M_3D},
                                    {A5, eq::game::CLSFRWK}, {A6, 0}, {A7, 0}}) ||
        !call_sound_word(c, 1252))
        return 1;
    return nap(c, 3, W_PUFF);
}
int puff_tick(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = ld(c, r[A9]);
    r[A9] += 32;
    if (!r[A0]) return delete_a8(c) ? die(c, a.sucide) : 1;
    if (!image(c)) return 1;
    r[A14] = gsp_sub(c, rd_word(c, r[A8] + D::OYPOS), rd_word(c, r[A13] + kData + 48), 0);
    wr_word(c, r[A8] + D::OYPOS, r[A14]);
    return nap(c, 3, W_PUFF);
}

// und_coffin_up (a process): two seconds on, the mat over the hole opens, the puffs and the coffin; when the coffin
// has sunk, the mat closes and the tombstone rises.
int rise_start(gsp_t *c)
{
    native::hit(rise);
    wr_word(c, a.close_door, 0);
    wr_word(c, a.close_floor, 0);
    return nap(c, eq::display::TSEC * 2, W_RISE);
}
int rise_mat(gsp_t *c)
{
    auto &r = c->r;
    r[A9] = a.mat_anim;
    const auto first = ld(c, r[A9]);
    r[A9] += 32;
    if (!piece(c, kHoleX << 16, kHoleY << 16, first, kMatBackZ)) return 1;
    return nap(c, 3, W_MAT);
}
int rise_mat_frame(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = ld(c, r[A9]);
    r[A9] += 32;
    if (r[A0]) {
        if (!image(c)) return 1;
        return nap(c, 3, W_MAT);
    }
    r[A11] = r[A8];
    r[A0] = a.matcof_b;
    if (!image(c) || !piece(c, kHoleX << 16, kHoleY << 16, a.matcof_a, kMatFrontZ)) return 1;
    return nap(c, 2, W_MAT_OPEN);
}
int rise_mat_open(gsp_t *c)
{
    if (!puffs(c, kPuffs) || !create(c, 0, a.coffin_process)) return 1;
    return nap(c, 1, W_FLOOR_WAIT);
}
int rise_floor_wait(gsp_t *c)
{
    if (!rd_word(c, a.close_floor)) return nap(c, 1, W_FLOOR_WAIT);
    return nap(c, 15, W_FLOOR_CLOSE);
}
int rise_mat_close_step(gsp_t *c)
{
    auto &r = c->r;
    r[A9] -= 32;
    r[A0] = ld(c, r[A9]);
    if (!image(c)) return 1;
    return nap(c, 3, W_MAT_CLOSE);
}
int rise_floor_close(gsp_t *c)
{
    if (!delete_a8(c)) return 1;
    c->r[A9] = a.mat_anim2;
    c->r[A8] = c->r[A11];
    return rise_mat_close_step(c);
}
int rise_mat_closed(gsp_t *c)
{
    if (c->r[A9] != a.mat_anim) return rise_mat_close_step(c);
    if (!delete_a8(c)) return 1;
    return nap(c, 3, W_MAT_GONE);
}
int rise_stone(gsp_t *c)
{
    auto &r = c->r;
    native::hit(floor_closed);
    wr_word(c, a.close_floor, 2);
    if (!sound(c, 0x0F)) return 1;
    r[A9] = a.stone;
    const auto first = ld(c, r[A9]);
    r[A9] += 32;
    save_register(c, r[A9]);
    if (!piece(c, kHoleX << 16, (kHoleY - 18) << 16, first, kMatBackZ)) return 1;
    r[A9] = restore_register(c);
    return nap(c, 4, W_STONE_FIRST);
}
int rise_stone_frame(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = ld(c, r[A9]);
    r[A9] += 32;
    if (r[A0]) {
        if (!image(c)) return 1;
        return nap(c, 4, W_STONE);
    }
    native::hit(stone_up);
    wr_word(c, a.close_floor, 3);
    wr_word(c, a.finish, 3);
    return die(c, a.sucide);
}

// do_up_coffin (a process): the coffin rises (4 pixels a tick), opens, hovers until told to close, closes on the
// wrestler, shakes, sinks with puffs; then the floor may close.
int coffin_start(gsp_t *c)
{
    auto &r = c->r;
    native::hit(coffin);
    r[A9] = a.cof_anim1;
    r[A10] = (kHoleY + 108) << 16;
    if (!piece(c, (kHoleX + 7) << 16, r[A10], a.coffin01, kCoffinBackZ)) return 1;
    st(c, r[A13] + kData, r[A8]);
    if (!sound(c, 0x14)) return 1;
    wr_word(c, r[A8] + D::OSIZEY, kCoffinStep);
    return nap(c, 1, W_COFFIN_UP);
}
int coffin_open_step(gsp_t *c);
int coffin_up(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, r[A8] + D::OSIZEY);
    if (r[A14] == 136) return coffin_open_step(c);
    wr_word(c, r[A8] + D::OSIZEY, gsp_add(c, r[A14], kCoffinStep, 0));
    wr_word(c, r[A8] + D::OYPOS, gsp_sub(c, rd_word(c, r[A8] + D::OYPOS), kCoffinStep, 0));
    return nap(c, 1, W_COFFIN_UP);
}
int coffin_open_step(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = ld(c, r[A9]);
    r[A9] += 32;
    if (r[A0] != a.coffin05) {
        if (!image(c)) return 1;
        return nap(c, 3, W_DOOR_OPEN);
    }
    native::hit(door_open);
    wr_word(c, a.close_door, 1);
    if (!image(c)) return 1;
    r[A14] = rd_word(c, r[A8] + D::OYPOS);
    if (!piece(c, (kHoleX + 7) << 16, r[A14] << 16, a.coffin6a, kCoffinFrontZ)) return 1;
    const auto data = r[A13] + kData;
    st(c, data + 32, r[A8]);
    r[A9] = ld(c, data);
    wr_word(c, data + 64, kHoleX + 7);
    wr_word(c, data + 80, rd_word(c, r[A9] + D::OYPOS));
    r[A10] = ld(c, data + 32);
    if (!create(c, 0, a.hover_process)) return 1;
    st(c, data + 96, r[A0]);
    return nap(c, 3, W_CLOSE_WAIT);
}
int coffin_close_step(gsp_t *c)
{
    auto &r = c->r;
    const auto data = r[A13] + kData;
    r[A9] -= 32;
    r[A0] = ld(c, r[A9]);
    if (r[A0] == a.coffin02) {
        native::hit(front_off);
        r[A8] = ld(c, data + 32);
        save_register(c, r[A0]);
        if (!delete_a8(c)) return 1;
        r[A0] = restore_register(c);
        r[A8] = ld(c, data);
        wr_word(c, r[A8] + D::OZPOS, kDoorCloseZ);
    }
    if (!image(c)) return 1;
    return nap(c, 1, W_DOOR_CLOSE);
}
int coffin_close_wait(gsp_t *c)
{
    auto &r = c->r;
    const auto door = rd_word(c, a.close_door);
    gsp_sub(c, door, 2, 0);
    if (static_cast<int32_t>(door) < 2) return nap(c, 3, W_CLOSE_WAIT);
    native::hit(door_closing);
    if (!call_cpp<remove_process>(c, {{A0, ld(c, r[A13] + kData + 96)}})) return 1;
    r[A8] = ld(c, r[A13] + kData);
    r[A9] = a.cof_anim2;
    return coffin_close_step(c);
}
int coffin_shake(gsp_t *c)
{
    auto &r = c->r;
    const auto data = r[A13] + kData;
    r[A0] = gsp_sub(c, random_below(c, 4), 2, 0);
    wr_word(c, r[A8] + D::OXPOS, gsp_add(c, rd_word(c, data + 64), r[A0], 0));
    r[A0] = gsp_sub(c, random_below(c, 2), 2, 0);
    wr_word(c, r[A8] + D::OYPOS, gsp_add(c, rd_word(c, data + 80), r[A0], 0));
    return nap(c, 1, W_SHAKE);
}
int coffin_closed(gsp_t *c)
{
    auto &r = c->r;
    if (r[A9] != a.cof_anim1) return coffin_close_step(c);
    r[A0] = a.coffin01;
    if (!image(c)) return 1;
    wr_word(c, a.close_door, 3);
    if (!sound(c, 0x3D)) return 1;
    r[A9] = 16;
    return coffin_shake(c);
}
int coffin_sink_step(gsp_t *c)
{
    if (!create(c, 0, a.puff_process)) return 1;
    return nap(c, 1, W_SINK);
}
int coffin_shaken(gsp_t *c)
{
    auto &r = c->r;
    if (--r[A9]) return coffin_shake(c);
    const auto data = r[A13] + kData;
    wr_word(c, r[A8] + D::OXPOS, rd_word(c, data + 64));
    wr_word(c, r[A8] + D::OYPOS, rd_word(c, data + 80));
    if (!puffs(c, kPuffs) || !sound(c, 0x11)) return 1;
    wr_word(c, r[A8] + D::OSIZEY, 136);
    return coffin_sink_step(c);
}
int coffin_sink(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, r[A8] + D::OSIZEY);
    gsp_sub(c, r[A14], 1, 0);
    if (static_cast<int32_t>(r[A14]) <= 1) {
        native::hit(sunk);
        if (!delete_a8(c)) return 1;
        wr_word(c, a.close_floor, 1);
        return die(c, a.sucide);
    }
    wr_word(c, r[A8] + D::OSIZEY, gsp_sub(c, r[A14], kCoffinStep, 0));
    wr_word(c, r[A8] + D::OYPOS, gsp_add(c, rd_word(c, r[A8] + D::OYPOS), kCoffinStep, 0));
    return coffin_sink_step(c);
}

// hover_coffin (a process, a9 / a10 the coffin's pieces): bobbing 2 pixels, puffs at the bottom; until killed.
int hover_start(gsp_t *c)
{
    c->r[A11] = rd_word(c, c->r[A10] + D::OYPOS);
    c->r[A8] = 1;
    return nap(c, 7, W_HOVER);
}
int hover_tick(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, r[A9] + D::OYPOS, gsp_add(c, rd_word(c, r[A9] + D::OYPOS), r[A8], 0));
    r[A14] = gsp_add(c, rd_word(c, r[A10] + D::OYPOS), r[A8], 0);
    wr_word(c, r[A10] + D::OYPOS, r[A14]);
    const auto t = gsp_sub(c, r[A14], r[A11], 0);
    r[A14] = static_cast<int32_t>(t) < 0 ? 0u - t : t;
    gsp_sub(c, r[A14], 2, 0);
    if (static_cast<int32_t>(r[A14]) <= 2) return nap(c, 7, W_HOVER);
    if (r[A8] >> 31) {
        native::hit(hover_down);
        r[A8] = 1;
        return nap(c, 7, W_HOVER);
    }
    native::hit(hover);
    r[A8] = ~1u;
    for (int i = 0; i < 8; ++i)
        if (!create(c, 0, a.puff_process)) return 1;
    return nap(c, 7, W_HOVER);
}

// The animation code's status: MODE_STATUS in ANIMODE as a flag (is_door_open, is_guy_up, is_he_in).
template <uint32_t Flag>
void status_from_flag(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = fighter_track(c, r[A13], FighterTrack::main).read(TrackWord::mode) & ~eq::anim::MODE_STATUS;
    const uint32_t flag = Flag == 0 ? a.close_door : Flag == 1 ? a.guy_up : a.guy_in;
    r[A14] = rd_word(c, flag);
    if (r[A14]) {
        native::hit(status_set);
        r[A1] |= eq::anim::MODE_STATUS;
    }
    fighter_track(c, r[A13], FighterTrack::main).write(TrackWord::mode, r[A1]);
}

// An animation for the beaten wrestler (dead_wrestler) from the process a13 (PUSH a13).
bool dead_animation(gsp_t *c, uint32_t script)
{
    auto &r = c->r;
    save_register(c, r[A13]);
    r[A13] = ld(c, a.dead);
    if (!call_cpp<change_anim1a>(c, {{A0, script}})) return false;
    r[A13] = restore_register(c);
    return true;
}

// make_wres_disappear: the door shut (3), the beaten wrestler vanishes; the status.
bool make_disappear(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = fighter_track(c, r[A13], FighterTrack::main).read(TrackWord::mode) & ~eq::anim::MODE_STATUS;
    r[A14] = rd_word(c, a.close_door);
    if (r[A14] == 3) {
        native::hit(vanished);
        save_register(c, r[A1]);
        if (!dead_animation(c, a.disappear)) return false;
        r[A1] = restore_register(c);
        r[A1] |= eq::anim::MODE_STATUS;
    }
    fighter_track(c, r[A13], FighterTrack::main).write(TrackWord::mode, r[A1]);
    return true;
}

// adjust_facing / adjust_taker_facing: facing left-down and flipped, or right-up and not.
template <bool Left>
void face(gsp_t *c)
{
    auto &r = c->r;
    constexpr uint32_t ld_ = eq::game::MOVE_LEFT | eq::game::MOVE_DOWN, ru = eq::game::MOVE_RIGHT | eq::game::MOVE_UP;
    r[A14] = fighter_word(c, r[A13], FighterWord::facing);
    r[A14] = Left ? (r[A14] | ld_) & ~ru : (r[A14] & ~ld_) | ru;
    set_fighter_word(c, r[A13], FighterWord::facing, r[A14]);
    r[A14] = rd_word(c, r[A13] + P::OBJ_CONTROL);
    r[A14] = Left ? r[A14] | D::M_FLIPH : r[A14] & ~D::M_FLIPH;
    wr_word(c, r[A13] + P::OBJ_CONTROL, r[A14]);
}

// check_roll: near the front of the ring he rolls down (do_roll); the status.
bool check_roll(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = fighter_track(c, r[A13], FighterTrack::main).read(TrackWord::mode) & ~eq::anim::MODE_STATUS;
    r[A1] = rd_word(c, r[A13] + P::OBJ_ZPOSINT);
    gsp_sub(c, r[A1], eq::ring::RING_Z_CENTER + 20, 0);
    if (static_cast<int32_t>(r[A1]) <= static_cast<int32_t>(eq::ring::RING_Z_CENTER + 20)) {
        native::hit(rolled);
        r[A1] = rd_word(c, r[A13] + P::STICK_VAL_CUR) | eq::game::MOVE_DOWN;
        wr_word(c, r[A13] + P::STICK_VAL_CUR, r[A1]);
        save_register(c, r[A0]);
        { Frame frame(c); do_roll(c); }
        r[A0] = restore_register(c);
        r[A0] |= eq::anim::MODE_STATUS;
    }
    fighter_track(c, r[A13], FighterTrack::main).write(TrackWord::mode, r[A0]);
    return true;
}

// stand_wrestler / dizzy_wrestler: his standing / dizzy animation (FACETBL).
template <bool Dizzy>
bool wrestler_animation(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = ld(c, (fighter_word(c, r[A13], FighterWord::character) << 5) + (Dizzy ? a.dizzy_table : a.stand_table));
    return call_cpp<change_anim1a>(c);
}

// set_speeds: the beaten wrestler's velocities to the coffin in 16 ticks (not behind it).
void set_speeds(gsp_t *c)
{
    auto &r = c->r;
    native::hit(speeds);
    r[A2] = rd_word(c, r[A13] + P::OBJ_XPOSINT);
    r[A1] = gsp_sub(c, kHoleX + 7, r[A2], 0);
    r[A2] = kMoveTicks;
    r[A1] = gsp_sll(c, r[A1], 16);
    r[A1] = signed_quotient(c, r[A1], r[A2]);
    st(c, r[A13] + P::OBJ_XVEL, r[A1]);
    r[A2] = rd_word(c, r[A13] + P::OBJ_ZPOSINT);
    gsp_sub(c, r[A2], kWrestlerZ, 0);
    if (static_cast<int32_t>(r[A2]) < static_cast<int32_t>(kWrestlerZ)) {
        native::hit(speeds_front);
        r[A2] = kWrestlerZ;
        wr_word(c, r[A13] + P::OBJ_ZPOSINT, r[A2]);
    }
    r[A1] = gsp_sub(c, kWrestlerZ, r[A2], 0);
    r[A2] = kMoveTicks;
    r[A1] = gsp_sll(c, r[A1], 16);
    r[A1] = signed_quotient(c, r[A1], r[A2]);
    st(c, r[A13] + P::OBJ_ZVEL, r[A1]);
}

// raise_dead (a process): half a second on, the beaten wrestler gets up dizzy.
int raise_start(gsp_t *c)
{
    native::hit(raised);
    return nap(c, eq::display::TSEC / 2, W_RAISE);
}
int raise_now(gsp_t *c)
{
    return dead_animation(c, a.raise_anim) ? die(c, a.sucide) : 1;
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
template <void (*F)(gsp_t *)>
int leaf(gsp_t *c)
{
    F(c);
    return returns(c);
}

void signal_coffin(gsp_t *c, uint32_t flag, uint32_t value)
{
    c->r[A14] = value;
    wr_word(c, flag, value);
}
void close_door(gsp_t *c) { signal_coffin(c, a.close_door, 2); }
void guy_is_up(gsp_t *c) { signal_coffin(c, a.guy_up, 1); }
void guy_is_in(gsp_t *c) { signal_coffin(c, a.guy_in, 1); }

bool push_to_coffin(gsp_t *c)
{
    native::hit(pushed);
    return dead_animation(c, a.push_anim);
}

struct CoffinCallback {
    const char *symbol;
    CoffinAnimationCallback invoke;
    gsp_native_fn legacy_entry;
    mutable uint32_t address = 0;
};

template <bool (*F)(gsp_t *)>
constexpr CoffinCallback coffin_script(const char *symbol)
{
    return {symbol, [](gsp_t *c) { return call_cpp<F>(c) && !c->stop; }, static_cast<gsp_native_fn>(entry<F>), 0};
}
template <void (*F)(gsp_t *)>
constexpr CoffinCallback coffin_script(const char *symbol)
{
    return {symbol, [](gsp_t *c) { const Frame frame(c); F(c); return !c->stop; }, static_cast<gsp_native_fn>(leaf<F>), 0};
}

const CoffinCallback coffin_scripts[] = {
    coffin_script<close_door>("close_door"),
    coffin_script<guy_is_up>("guy_is_up"),
    coffin_script<guy_is_in>("guy_is_in"),
    coffin_script<status_from_flag<0>>("is_door_open"),
    coffin_script<status_from_flag<1>>("is_guy_up"),
    coffin_script<status_from_flag<2>>("is_he_in"),
    coffin_script<make_disappear>("make_wres_disappear"),
    coffin_script<face<true>>("adjust_facing"),
    coffin_script<face<false>>("adjust_taker_facing"),
    coffin_script<check_roll>("check_roll"),
    coffin_script<wrestler_animation<false>>("stand_wrestler"),
    coffin_script<wrestler_animation<true>>("dizzy_wrestler"),
    coffin_script<set_speeds>("set_speeds"),
    coffin_script<push_to_coffin>("push_to_coffin"),
};
} // namespace

void bind_coffin_animation(const Symbols &s)
{
    bind_roll(s);
    a.close_door = s("close_the_door");
    a.guy_up = s("guy_up");
    a.guy_in = s("guy_in");
    a.dead = s("dead_wrestler");
    a.push_anim = s("push_in_anim");
    a.disappear = s("disappear_wrestler");
    a.stand_table = s("stand_table");
    a.dizzy_table = s("dizzy_table");
    for (const auto &script : coffin_scripts) script.address = s(script.symbol);
}

CoffinAnimationCallback coffin_animation_callback(uint32_t address)
{
    for (const auto &script : coffin_scripts)
        if (address && script.address == address) return script.invoke;
    return nullptr;
}

bool register_coffin_rise(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_coffin_animation(s);
    bind_sound_port(s);
    bind_sound_effects(s);
    bind_object_lists(s);
    bind_process_lists(s);
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.puffs = s("__blk207#ltl_puff");
    a.close_floor = s("close_the_floor");
    a.finish = s("finish_completed");
    a.mat_anim = s("__blk214#mat_anim");
    a.mat_anim2 = s("__blk214#mat_anim2");
    a.cof_anim1 = s("__blk214#cof_anim1");
    a.cof_anim2 = s("__blk214#cof_anim2");
    a.stone = s("__blk214#tstone_test");
    a.matcof_a = s("MATCOF05A");
    a.matcof_b = s("MATCOF05B");
    a.coffin01 = s("COFFIN01");
    a.coffin02 = s("COFFIN02");
    a.coffin05 = s("COFFIN05");
    a.coffin6a = s("COFFIN6A");
    a.puff_process = s("ltl_exp");
    a.coffin_process = s("do_up_coffin");
    a.hover_process = s("hover_coffin");
    a.raise_anim = s("raise_dead_anim");
    const char *wakes[] = {"FINISEQ::ltl_exp.wake", "FINISEQ::__blk207.puff_lp.wake", "FINISEQ::und_coffin_up.wake",
                           "FINISEQ::__blk214.man_loop.wake", "FINISEQ::__blk214.do_open_mat.wake",
                           "FINISEQ::__blk214.wait_fclose.wake1", "FINISEQ::__blk214.wait_fclose.wake2",
                           "FINISEQ::__blk214.fc_loop.wake1", "FINISEQ::__blk214.fc_loop.wake2",
                           "FINISEQ::__blk214.fc_loop.wake3", "FINISEQ::__blk214.stn_up.wake",
                           "FINISEQ::__blk214.mv_up_lp.wake", "FINISEQ::__blk214.open_lp.wake",
                           "FINISEQ::__blk214.wait_to_close.wake", "FINISEQ::__blk214.no_z_adj.wake",
                           "FINISEQ::__blk214.shk_lp.wake", "FINISEQ::__blk214.mv_dn_lp.wake",
                           "FINISEQ::__blk249.do_agin.wake", "FINISEQ::raise_dead.wake"};
    for (int i = 0; i < 19; ++i) a.wakes[i] = s(wakes[i]);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("ltl_exp"), puff_start},
        {a.wakes[W_PUFF_START], puff_made},
        {a.wakes[W_PUFF], puff_tick},
        {s("und_coffin_up"), rise_start},
        {a.wakes[W_RISE], rise_mat},
        {a.wakes[W_MAT], rise_mat_frame},
        {a.wakes[W_MAT_OPEN], rise_mat_open},
        {a.wakes[W_FLOOR_WAIT], rise_floor_wait},
        {a.wakes[W_FLOOR_CLOSE], rise_floor_close},
        {a.wakes[W_MAT_CLOSE], rise_mat_closed},
        {a.wakes[W_MAT_GONE], rise_stone},
        {a.wakes[W_STONE_FIRST], rise_stone_frame},
        {a.wakes[W_STONE], rise_stone_frame},
        {s("do_up_coffin"), coffin_start},
        {a.wakes[W_COFFIN_UP], coffin_up},
        {a.wakes[W_DOOR_OPEN], coffin_open_step},
        {a.wakes[W_CLOSE_WAIT], coffin_close_wait},
        {a.wakes[W_DOOR_CLOSE], coffin_closed},
        {a.wakes[W_SHAKE], coffin_shaken},
        {a.wakes[W_SINK], coffin_sink},
        {s("hover_coffin"), hover_start},
        {a.wakes[W_HOVER], hover_tick},
        {s("raise_dead"), raise_start},
        {a.wakes[W_RAISE], raise_now},
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!register_native(address, 1, fn, "coffin finish")) {
            error = "cannot register the coffin finish";
            return false;
        }
    for (const auto &script : coffin_scripts)
        if (!register_native(script.address, 1, script.legacy_entry, "coffin finish")) {
            error = std::string("cannot register coffin callback ") + script.symbol;
            return false;
        }
    return true;
}
} // namespace wwf::game

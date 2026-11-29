// REACT*.ASM: how a wrestler reacts to the hit that landed on him (a13 = the one hit, a10 = the attacker).
//
// wrestler_hit picks the reaction from the attack mode's table. A reaction checks the victim's mode (a block turns
// the hit into a flail), plays the wrestler's sounds (WRSNDX), sets his animation by wrestler (FACETBL), and his
// fall or push velocities away from the attacker. hit_damage_pending can be cancelled here.
#include "game/reactions.h"

#include <string>
#include <tuple>

#include "game/lifebar.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace N = eq::anim;
namespace S = eq::sound_h;

struct {
    uint32_t master, defaults, damage_pending;
    uint32_t block_hit, block_hit_flail, flash_white, set_getup_time, wres_collis_off, ck_live_teammates,
        do_scream, triple_sound;
    uint32_t fall_back_tbl, hitonground_tbl, knockdwn_tbl, losebal_tbl;
    uint32_t rndper, call_face_hit, call_drop_kick, call_mid_hit, call_nasty_move, call_average_move,
        shake_all_ropes, shaker2, head_hit2_tbl, knee_hit_tbl, quick_knee_tbl, knockdwn4_tbl, spin_head_tbl,
        jump_head_tbl, fall_back2_tbl, shn_combo_run_stomp, shn_run_stomp, dnk_belly, und_flying_butt_drop,
        lex_flying_ground_punch;
} a;

native::Probe p_blocked("reactions: blocked: flail"), p_alive("reactions: still alive: mode normal"),
    p_dead("reactions: no life left"), p_teammates("reactions: undertaker lifted by teammates check"),
    p_flight("reactions: no live teammates: sent up"), p_left("reactions: falls left"),
    p_ignored("reactions: elbow drop on a standing wrestler: ignored"), p_ground("reactions: hit on the ground"),
    p_knockdown("reactions: low: knocked down"), p_fall_back("reactions: high: falls back"),
    p_push_block("reactions: gut push into a block"), p_last_point("reactions: push on the last point: no damage"),
    p_repeat("reactions: combo uppercut repeated"), p_face("reactions: face hit"),
    p_drop_kick("reactions: drop kick knocks back"), p_bounce("reactions: a dive bounces off the body"),
    p_combo_stomp("reactions: combo stomp turns him round");

uint32_t my(gsp_t *c, uint32_t field) { return rd_word(c, c->r[A13] + field); }

// SETMODE m (a0 kept).
void setmode(gsp_t *c, uint32_t m)
{
    if (my(c, P::PLYRMODE) != P::MODE_DEAD) wr_word(c, c->r[A13] + P::PLYRMODE, m);
    set_result_flags(c, c->r[A0]);
}

// WRSNDXI a13,snd: the victim's own sound for move `snd`, else the default; none if that is 0. a0, a1 kept.
bool wrsndx(gsp_t *c, uint32_t snd)
{
    auto &r = c->r;
    const uint32_t a0 = r[A0], a1 = r[A1];
    r[SP] -= 64;  // PUSH a0,a1
    wr_long(c, r[SP] + 32, a0);
    wr_long(c, r[SP], a1);
    r[A14] = S::LAST_MOVE + 1;
    r[A1] = my(c, P::WRESTLERNUM) * r[A14] * 16 + snd * 16 + a.master;
    r[A0] = rd_word(c, r[A1]);
    bool ok = true;
    if (r[A0]) {
        if (static_cast<int32_t>(r[A0]) < 0) {
            r[A1] = a.defaults + snd * 16;
            r[A0] = rd_word(c, r[A1]);
        }
        if (r[A0]) ok = call_cpp<play_table_sound>(c);
    }
    r[SP] += 64;  // PULL a0,a1
    r[A1] = a1;
    r[A0] = a0;
    set_result_flags(c, r[A0]);
    return ok;
}

// FACETBL tbl: a0 = the wrestler's entry.
uint32_t facetbl(gsp_t *c, uint32_t table) { return c->r[A0] = rd_long(c, table + my(c, P::WRESTLERNUM) * 32); }

bool anim1a(gsp_t *c)
{
    const Frame f(c);
    return change_anim1a(c);
}

// GETLIFE: a0 = his health (Z: none left).
bool getlife(gsp_t *c)
{
    c->r[A1] = my(c, P::PLYRNUM);
    const Frame f(c);
    get_health(c);
    return true;
}

// Away from the attacker: a2 to the right if the attacker is on his left, else negated (cmp a0,a1 / jrgt).
void away_x(gsp_t *c, uint32_t speed)
{
    auto &r = c->r;
    r[A2] = speed;
    r[A0] = rd_word(c, r[A10] + P::OBJ_XPOSINT);
    r[A1] = my(c, P::OBJ_XPOSINT);
    gsp_sub(c, r[A1], r[A0], 0);
    if (!(!(c->n ^ c->v) && !c->z)) {
        native::hit(p_left);
        r[A2] = gsp_sub(c, 0, r[A2], 0);
    }
    wr_long(c, r[A13] + P::OBJ_XVEL, r[A2]);
}

bool collis_off(gsp_t *c) { return call(c, a.wres_collis_off); }

// A blocking victim: the caller hands the hit to block_hit / block_hit_flail.
bool blocked(gsp_t *c)
{
    c->r[A1] = my(c, P::PLYRMODE);
    gsp_sub(c, c->r[A1], P::MODE_BLOCK, 0);
    if (!c->z) return false;
    native::hit(p_blocked);
    return true;
}

// The fall back of both uppercuts, up to the y velocity.
bool uppercut_fall(gsp_t *c)
{
    auto &r = c->r;
    if (!getlife(c)) return false;
    if (c->z) native::hit(p_dead);
    else {
        native::hit(p_alive);
        setmode(c, P::MODE_NORMAL);
    }
    if (!wrsndx(c, S::UPRCUT_L1) || !wrsndx(c, S::UPRCUT_L2)) return false;
    facetbl(c, a.fall_back_tbl);
    if (!anim1a(c) || !call(c, a.flash_white)) return false;
    wr_word(c, r[A13] + P::ROLL_POS, r[A0] = 0);
    c->z = 1;
    return call(c, a.set_getup_time);
}

// AMODE_UPRCUT: knocked back and up (higher for Yokozuna's and the Undertaker's victims; with no live teammates,
// the Undertaker sends him flying).
bool hit_uprcut(gsp_t *c)
{
    auto &r = c->r;
    if (blocked(c)) return call(c, a.block_hit_flail);
    if (!uppercut_fall(c)) return false;
    r[A0] = 0x000F0000u;  // [15,0]
    r[A14] = rd_word(c, r[A10] + P::WRESTLERNUM);
    if (gsp_sub(c, r[A14], 3, 0), !c->z) {
        r[A0] = 0x000D0000u;
        if (gsp_sub(c, r[A14], 2, 0), c->z) {
            native::hit(p_teammates);
            r[A0] = r[A13];
            if (!call(c, a.ck_live_teammates)) return false;
            r[A0] = 0x000B0000u;
            if (!c->c) {
                native::hit(p_flight);
                r[A0] = 0x00120000u;
            }
        }
    }
    wr_long(c, r[A13] + P::OBJ_YVEL, r[A0]);
    away_x(c, 0x00020000u);
    return collis_off(c);
}

// AMODE_UPRCUT2 (the combo's): the same fall, uninterruptible; a lower lift once the attacker repeats it.
bool hit_combo_uprcut(gsp_t *c)
{
    auto &r = c->r;
    if (blocked(c)) return call(c, a.block_hit);
    if (!uppercut_fall(c)) return false;
    wr_word(c, r[A13] + P::ANIMODE, r[A0] = N::MODE_UNINT | N::MODE_NOAUTOFLIP | N::MODE_OVERLAP);
    r[A1] = rd_long(c, r[A13] + P::WHOHITME);
    r[A0] = 0x00070000u;
    r[A2] = gsp_sub(c, rd_word(c, r[A1] + P::RPT_COUNT), 1, 0);
    if (!c->z) {
        native::hit(p_repeat);
        r[A0] = 0x00030000u;
    }
    wr_long(c, r[A13] + P::OBJ_YVEL, r[A0]);
    away_x(c, 0x00018000u);
    return collis_off(c);
}

// AMODE_LBOWDROP: only on one lying down.
bool hit_lbowdrop(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = my(c, P::PLYRMODE);
    if ((gsp_sub(c, r[A0], P::MODE_NORMAL, 0), c->z) || (gsp_sub(c, r[A0], P::MODE_BLOCK, 0), c->z)) {
        native::hit(p_ignored);
        wr_word(c, a.damage_pending, r[A14] = 0);
        c->z = 1;
        return collis_off(c);
    }
    if (!wrsndx(c, S::LBOWDROP_L1) || !wrsndx(c, S::LBOWDROP_L2)) return false;
    if (!call(c, a.triple_sound, {{A0, 0x33}}) || !collis_off(c)) return false;
    facetbl(c, a.hitonground_tbl);
    return anim1a(c) && collis_off(c);
}

// AMODE_BLBOWDROP (the big one, from above): a scream; on the ground the hit; standing low - knocked down, high -
// falls back and away.
bool hit_blbowdrop(gsp_t *c)
{
    auto &r = c->r;
    if (!call(c, a.do_scream)) return false;
    if (!wrsndx(c, S::FLYKICK_L1) || !wrsndx(c, S::FLYKICK_L2) || !wrsndx(c, S::LBOWDROP_L1) ||
        !wrsndx(c, S::LBOWDROP_L2) || !collis_off(c))
        return false;
    r[A0] = my(c, P::PLYRMODE);
    if ((gsp_sub(c, r[A0], P::MODE_ONGROUND, 0), c->z) || (gsp_sub(c, r[A0], P::MODE_DEAD, 0), c->z)) {
        native::hit(p_ground);
        facetbl(c, a.hitonground_tbl);
        return anim1a(c) && collis_off(c);
    }
    setmode(c, P::MODE_NORMAL);
    r[A14] = my(c, P::OBJ_YPOSINT);
    r[A0] = my(c, P::GROUND_Y);
    r[A14] = gsp_sub(c, r[A14], r[A0], 0);
    if (gsp_sub(c, r[A14], 20, 0), c->n ^ c->v) {
        native::hit(p_knockdown);
        if (!call(c, a.set_getup_time)) return false;
        facetbl(c, a.knockdwn_tbl);
        return anim1a(c) && collis_off(c);
    }
    native::hit(p_fall_back);
    if (!call(c, a.triple_sound, {{A0, 0x43}})) return false;
    facetbl(c, a.fall_back_tbl);
    if (!anim1a(c) || !collis_off(c)) return false;
    away_x(c, 0x00030000u);
    wr_long(c, r[A13] + P::OBJ_YVEL, r[A0] = 0xFFFD0000u);  // -30000h
    return true;
}

bool hit_rets(gsp_t *) { return true; }  // hit_grabhold, hit_grabfling

// The push (after its own start): loses balance away from the attacker; on his last point of health, no damage.
bool push_tail(gsp_t *c)
{
    auto &r = c->r;
    away_x(c, 0x00080000u);
    if (!wrsndx(c, S::PUSH_L1) || !wrsndx(c, S::PUSH_L2)) return false;
    r[A1] = my(c, P::PLYRNUM);
    {
        const Frame f(c);
        get_health(c);
    }
    r[A0] = gsp_sub(c, r[A0], 1, 0);
    if (c->z) {
        native::hit(p_last_point);
        wr_word(c, a.damage_pending, r[A0] = 0);
        c->z = 1;
    }
    return collis_off(c);
}

bool push_start(gsp_t *c)
{
    auto &r = c->r;
    setmode(c, P::MODE_NORMAL);
    wr_long(c, r[A10] + P::OBJ_XVEL, r[A0] = 0);  // the attacker stops
    c->z = 1;
    facetbl(c, a.losebal_tbl);
    return anim1a(c) && push_tail(c);
}

bool hit_push(gsp_t *c) { return push_start(c); }

bool hit_gutpush(gsp_t *c)
{
    if (blocked(c)) {
        native::hit(p_push_block);
        wr_long(c, c->r[A13] + P::OBJ_XVEL, c->r[A0] = 0);
        c->z = 1;
        return call(c, a.block_hit_flail);
    }
    return push_start(c);
}


// FACE24TBL tbl: a0 = the wrestler's "2" entry, or the "4" one when he does not face up (a14 = FACING_DIR).
uint32_t face24tbl(gsp_t *c, uint32_t table)
{
    auto &r = c->r;
    r[A0] = my(c, P::WRESTLERNUM) << 6;
    r[A14] = my(c, P::FACING_DIR);
    if (!((r[A14] >> eq::game::MOVE_UP_BIT) & 1)) r[A0] += 32;
    return r[A0] = rd_long(c, table + r[A0]);
}

// SETMODE NORMAL unless his life is gone (GETLIFE / jrz).
bool normal_if_alive(gsp_t *c)
{
    if (!getlife(c)) return false;
    if (c->z) native::hit(p_dead);
    else {
        native::hit(p_alive);
        setmode(c, P::MODE_NORMAL);
    }
    return true;
}

// How high above his floor he is: OBJ_YPOSINT - GROUND_Y >= 20 (cmpi / jrge).
bool high_up(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = my(c, P::OBJ_YPOSINT);
    r[A0] = my(c, P::GROUND_Y);
    r[A14] = gsp_sub(c, r[A14], r[A0], 0);
    gsp_sub(c, r[A14], 20, 0);
    return !(c->n ^ c->v);
}

// ---- REACT3 ----

// AMODE big boot: a face hit (and a scream) - or, at a runner (by chance) or one in the air, a drop kick that
// knocks him back.
bool hit_bigboot(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = my(c, P::PLYRMODE);
    bool drop = false;
    if (gsp_sub(c, r[A1], P::MODE_RUNNING, 0), c->z) {
        if (!call(c, a.rndper, {{A0, 100}})) return false;
        drop = !(!c->c && !c->z);  // jrhi #face
    } else if (gsp_sub(c, r[A1], P::MODE_INAIR, 0), c->z) {
        drop = true;
    }
    if (!drop) {
        native::hit(p_face);
        if (!call(c, a.call_face_hit) || !getlife(c)) return false;
        if (!c->z) {
            if (!wrsndx(c, S::FLYKICK_L1) || !wrsndx(c, S::FLYKICK_L2) || !call(c, a.do_scream)) return false;
            setmode(c, P::MODE_NORMAL);
            face24tbl(c, a.head_hit2_tbl);
            if (!anim1a(c)) return false;
        }
        return collis_off(c);
    }
    native::hit(p_drop_kick);
    if (!call(c, a.call_drop_kick) || !wrsndx(c, S::LBOWDROP_L1) || !wrsndx(c, S::LBOWDROP_L2)) return false;
    if (!normal_if_alive(c)) return false;
    wr_word(c, r[A13] + P::ROLL_POS, r[A0] = 0);
    c->z = 1;
    if (!call(c, a.set_getup_time)) return false;
    facetbl(c, a.fall_back_tbl);
    if (!anim1a(c)) return false;
    away_x(c, 0x00030000u);
    return collis_off(c);
}

// AMODE knee: blocked; else a mid hit, the knee animation, and the attacker slows to an eighth.
bool hit_knee(gsp_t *c)
{
    auto &r = c->r;
    if (blocked(c)) return call(c, a.block_hit);
    if (!call(c, a.call_mid_hit) || !getlife(c)) return false;
    if (!c->z) {
        if (!wrsndx(c, S::KICK_L1) || !wrsndx(c, S::KICK_L2)) return false;
        setmode(c, P::MODE_NORMAL);
        face24tbl(c, a.knee_hit_tbl);
        if (!anim1a(c)) return false;
        r[A0] = gsp_sra(c, rd_long(c, r[A10] + P::OBJ_XVEL), 3);
        wr_long(c, r[A10] + P::OBJ_XVEL, r[A0]);
    }
    return collis_off(c);
}

// Knees to the head: up and the quick knee hit.
bool hit_headknees(gsp_t *c)
{
    auto &r = c->r;
    if (!wrsndx(c, S::KICK_L1) || !wrsndx(c, S::KICK_L2)) return false;
    wr_long(c, r[A13] + P::OBJ_YVEL, r[A0] = 0x00040000u);
    facetbl(c, a.quick_knee_tbl);
    return anim1a(c) && collis_off(c);
}

// The boxing punch: knocked back and down for five seconds.
bool hit_boxpunch(gsp_t *c)
{
    auto &r = c->r;
    if (blocked(c)) return call(c, a.block_hit_flail);
    if (!call(c, a.call_face_hit) || !wrsndx(c, S::FLYKICK_L1) || !wrsndx(c, S::FLYKICK_L2)) return false;
    if (!normal_if_alive(c)) return false;
    wr_word(c, r[A13] + P::GETUP_TIME, r[A0] = 5 * eq::display::TSEC);
    facetbl(c, a.fall_back_tbl);
    if (!anim1a(c)) return false;
    away_x(c, 0x00040000u);
    return collis_off(c);
}

// ---- REACT4 ----

// A body that lands on the attacker's dive bounces him (a dive of Doink's, the Undertaker's - and Lex's, higher):
// up, along z, stopped in x; all ropes shake and the screen quakes.
bool stomp_bounce(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_bounce);
    wr_long(c, r[A10] + P::OBJ_YVEL, r[A0] = 0x00050000u);
    wr_long(c, r[A10] + P::OBJ_ZVEL, r[A0] = 0x00010000u);
    wr_long(c, r[A10] + P::OBJ_XVEL, r[A0] = 0);
    c->z = 1;
    if (!call(c, a.shake_all_ropes)) return false;
    const uint32_t a10 = r[A10];
    r[SP] -= 32;  // PUSH a10
    wr_long(c, r[SP], a10);
    const bool ok = call(c, a.shaker2, {{A10, 8}});
    r[SP] += 32;  // PULL a10
    r[A10] = a10;
    set_result_flags(c, r[A10]);
    return ok && collis_off(c);
}

// AMODE stomp / butt stomp: only on one lying down (else no damage); the hit on the ground; sounds by the
// attacker's animation (a scream for Shawn's run stomps); some dives bounce.
bool hit_buttstomp(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = my(c, P::PLYRMODE);
    if ((gsp_sub(c, r[A0], P::MODE_NORMAL, 0), c->z) || (gsp_sub(c, r[A0], P::MODE_BLOCK, 0), c->z)) {
        native::hit(p_ignored);
        wr_word(c, a.damage_pending, r[A14] = 0);
        c->z = 1;
        return collis_off(c);
    }
    if (!collis_off(c)) return false;
    r[A0] = my(c, P::PLYRMODE);
    if (!(gsp_sub(c, r[A0], P::MODE_ONGROUND, 0), c->z) && !(gsp_sub(c, r[A0], P::MODE_DEAD, 0), c->z))
        return collis_off(c);
    native::hit(p_ground);
    facetbl(c, a.hitonground_tbl);
    if (!anim1a(c)) return false;
    r[A0] = rd_long(c, r[A10] + P::ANIBASE);
    if (r[A0] == a.shn_combo_run_stomp || r[A0] == a.shn_run_stomp) {
        if (!call(c, a.do_scream)) return false;
    } else if (!wrsndx(c, S::LBOWDROP_L1) || !wrsndx(c, S::LBOWDROP_L2) || !call(c, a.triple_sound, {{A0, 0x43}})) {
        return false;
    }
    r[A0] = rd_long(c, r[A10] + P::ANIBASE);
    if (r[A0] == a.dnk_belly || r[A0] == a.und_flying_butt_drop) return stomp_bounce(c);
    if (r[A0] == a.lex_flying_ground_punch) {  // callr #bounce, then higher
        {
            const Frame f(c);
            if (!stomp_bounce(c)) return false;
        }
        wr_long(c, r[A10] + P::OBJ_YVEL, r[A0] = 0x00040000u);
        return true;
    }
    return collis_off(c);
}

// The big stomp (and the hammer's): a scream, a hit on the ground - or knocked down / back from standing.
bool hit_bstomp(gsp_t *c)
{
    auto &r = c->r;
    if (!call(c, a.do_scream) || !collis_off(c)) return false;
    r[A0] = my(c, P::PLYRMODE);
    if ((gsp_sub(c, r[A0], P::MODE_ONGROUND, 0), c->z) || (gsp_sub(c, r[A0], P::MODE_DEAD, 0), c->z)) {
        native::hit(p_ground);
        facetbl(c, a.hitonground_tbl);
        return anim1a(c) && collis_off(c);
    }
    if (!call(c, a.do_scream) || !call(c, a.triple_sound, {{A0, 0x43}}) || !call(c, a.set_getup_time)) return false;
    setmode(c, P::MODE_NORMAL);
    bool down = !high_up(c);
    if (!down) {
        r[A0] = rd_word(c, r[A10] + P::WRESTLERNUM);
        if (gsp_sub(c, r[A0], 5, 0), c->z) down = true;  // Bam Bam's knocks down
    }
    if (down) {
        native::hit(p_knockdown);
        facetbl(c, a.knockdwn4_tbl);
        return anim1a(c) && collis_off(c);
    }
    native::hit(p_fall_back);
    facetbl(c, a.fall_back_tbl);
    if (!anim1a(c) || !collis_off(c)) return false;
    away_x(c, 0x00020000u);
    wr_long(c, r[A13] + P::OBJ_YVEL, r[A0] = 0xFFFC0000u);  // -40000h
    return true;
}

// The second big stomp: knocked down; in a combo he is turned round and put on his floor first.
bool hit_bstomp2(gsp_t *c)
{
    auto &r = c->r;
    if (blocked(c)) return call(c, a.block_hit_flail);
    if (!wrsndx(c, S::FLYKICK_L1) || !wrsndx(c, S::FLYKICK_L2) || !collis_off(c)) return false;
    r[A0] = my(c, P::PLYRMODE);
    if ((r[A1] = rd_word(c, r[A10] + P::COMBO_COUNT)) != 0) {
        native::hit(p_combo_stomp);
        wr_word(c, r[A13] + P::OBJ_CONTROL, r[A0] = my(c, P::OBJ_CONTROL) ^ eq::display::M_FLIPH);
        wr_long(c, r[A13] + P::OBJ_YVEL, r[A0] = 0);
        wr_word(c, r[A13] + P::OBJ_YPOSINT, my(c, P::GROUND_Y));
    } else if ((gsp_sub(c, r[A0], P::MODE_ONGROUND, 0), c->z) || (gsp_sub(c, r[A0], P::MODE_DEAD, 0), c->z)) {
        return collis_off(c);
    }
    if (!call(c, a.set_getup_time) || !call(c, a.do_scream) || !call(c, a.triple_sound, {{A0, 0x43}}) ||
        !call(c, a.call_nasty_move))
        return false;
    facetbl(c, a.knockdwn4_tbl);
    return anim1a(c) && collis_off(c);
}

bool hit_hammer(gsp_t *c)
{
    if (!call(c, a.triple_sound, {{A0, 0x45}}) || !call(c, a.call_nasty_move)) return false;
    if (blocked(c)) return call(c, a.block_hit);
    return hit_bstomp(c);  // jruc
}

// A head hit, or - from high up - a fall back and away.
bool head_or_fall(gsp_t *c, uint32_t head_table)
{
    auto &r = c->r;
    if (!getlife(c)) return false;
    if (c->z) return collis_off(c);
    if (!wrsndx(c, S::KICK_L1) || !wrsndx(c, S::KICK_L2)) return false;
    setmode(c, P::MODE_NORMAL);
    if (!high_up(c)) {
        face24tbl(c, head_table);
        return anim1a(c) && collis_off(c);
    }
    native::hit(p_fall_back);
    facetbl(c, a.fall_back_tbl);
    if (!anim1a(c) || !collis_off(c)) return false;
    away_x(c, 0x00030000u);
    return true;
}

bool hit_spinkick(gsp_t *c)
{
    if (blocked(c)) return call(c, a.block_hit_flail);
    if (!call(c, a.triple_sound, {{A0, 0x43}}) || !call(c, a.call_average_move)) return false;
    return head_or_fall(c, a.spin_head_tbl);
}

bool hit_jumpkick(gsp_t *c)
{
    if (blocked(c)) return call(c, a.block_hit_flail);
    return head_or_fall(c, a.jump_head_tbl);
}

// The clothesline: put just in front of the attacker in z, knocked down the way the attacker runs.
bool hit_cline(gsp_t *c)
{
    auto &r = c->r;
    if (blocked(c)) return call(c, a.block_hit_flail);
    if (!call(c, a.call_drop_kick) || !wrsndx(c, S::FLYKICK_L1) || !wrsndx(c, S::FLYKICK_L2)) return false;
    if (!normal_if_alive(c)) return false;
    wr_long(c, r[A10] + P::OBJ_ZVEL, r[A0] = 0);
    r[A0] = gsp_sub(c, rd_long(c, r[A10] + P::OBJ_ZPOS), 0x00010000u, 0);
    wr_long(c, r[A13] + P::OBJ_ZPOS, r[A0]);
    wr_word(c, r[A13] + P::ROLL_POS, r[A0]);
    if (!call(c, a.set_getup_time)) return false;
    facetbl(c, a.fall_back2_tbl);
    if (!anim1a(c)) return false;
    r[A2] = 0x00030000u;
    r[A0] = rd_long(c, r[A10] + P::OBJ_XVEL);
    set_result_flags(c, r[A0]);
    if (!(!c->n && !c->z)) r[A2] = gsp_sub(c, 0, r[A2], 0);  // jrp
    wr_long(c, r[A13] + P::OBJ_XVEL, r[A2]);
    return collis_off(c);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

bool register_reactions(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    a = {s("MASTER_SOUND_TABLE"), s("DEFAULT_SOUND_TABLE"), s("hit_damage_pending"), s("block_hit"),
         s("block_hit_flail"), s("flash_white"), s("set_getup_time"), s("wres_collis_off"), s("ck_live_teammates"),
         s("DO_SCREAM"), s("triple_sound"), s("fall_back_tbl"), s("hitonground_tbl"), s("__blk229#knockdwn"),
         s("__blk259#losebal")};
    a.rndper = s("RNDPER");
    a.call_face_hit = s("CALL_FACE_HIT");
    a.call_drop_kick = s("CALL_DROP_KICK");
    a.call_mid_hit = s("CALL_MID_HIT");
    a.call_nasty_move = s("CALL_NASTY_MOVE");
    a.call_average_move = s("CALL_AVERAGE_MOVE");
    a.shake_all_ropes = s("shake_all_ropes");
    a.shaker2 = s("SHAKER2");
    a.head_hit2_tbl = s("head_hit2_tbl");
    a.knee_hit_tbl = s("knee_hit_tbl");
    a.quick_knee_tbl = s("__blk230#knee_hit");
    a.knockdwn4_tbl = s("knockdwn");
    a.spin_head_tbl = s("__blk224#head_hit2");
    a.jump_head_tbl = s("__blk268#head_hit2");
    a.fall_back2_tbl = s("__blk243#fall_back2");
    a.shn_combo_run_stomp = s("shn_combo_run_stomp_anim");
    a.shn_run_stomp = s("shn_run_stomp_anim");
    a.dnk_belly = s("dnk_belly_anim");
    a.und_flying_butt_drop = s("und_flying_butt_drop_anim");
    a.lex_flying_ground_punch = s("lex_flying_ground_punch_anim");
    if (!error.empty()) return false;
    const std::tuple<const char *, gsp_native_fn> regs[] = {
        {"hit_uprcut", entry<hit_uprcut>},       {"hit_combo_uprcut", entry<hit_combo_uprcut>},
        {"hit_lbowdrop", entry<hit_lbowdrop>},   {"hit_blbowdrop", entry<hit_blbowdrop>},
        {"hit_grabhold", entry<hit_rets>},       {"hit_grabfling", entry<hit_rets>},
        {"hit_gutpush", entry<hit_gutpush>},     {"hit_push", entry<hit_push>},
        {"hit_bigboot", entry<hit_bigboot>},     {"hit_knee", entry<hit_knee>},
        {"hit_headknees", entry<hit_headknees>}, {"hit_boxpunch", entry<hit_boxpunch>},
        {"hit_buttstomp", entry<hit_buttstomp>}, {"hit_bstomp", entry<hit_bstomp>},
        {"hit_bstomp2", entry<hit_bstomp2>},     {"hit_hammer", entry<hit_hammer>},
        {"hit_spinkick", entry<hit_spinkick>},   {"hit_cline", entry<hit_cline>},
        {"hit_headhold", entry<hit_rets>},       {"hit_jumpkick", entry<hit_jumpkick>},
    };
    for (const auto &[name, fn] : regs) {
        const uint32_t addr = s(name);
        if (!error.empty()) return false;
        if (gsp_native_find(addr)) continue;  // two labels on one routine (hit_grabhold, hit_grabfling)
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register reaction ") + name;
            return false;
        }
    }
    return true;
}

}  // namespace wwf::game

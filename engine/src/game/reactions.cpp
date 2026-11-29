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
} a;

native::Probe p_blocked("reactions: blocked: flail"), p_alive("reactions: still alive: mode normal"),
    p_dead("reactions: no life left"), p_teammates("reactions: undertaker lifted by teammates check"),
    p_flight("reactions: no live teammates: sent up"), p_left("reactions: falls left"),
    p_ignored("reactions: elbow drop on a standing wrestler: ignored"), p_ground("reactions: hit on the ground"),
    p_knockdown("reactions: low: knocked down"), p_fall_back("reactions: high: falls back"),
    p_push_block("reactions: gut push into a block"), p_last_point("reactions: push on the last point: no damage"),
    p_repeat("reactions: combo uppercut repeated");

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
    if (!error.empty()) return false;
    const std::tuple<const char *, gsp_native_fn> regs[] = {
        {"hit_uprcut", entry<hit_uprcut>},       {"hit_combo_uprcut", entry<hit_combo_uprcut>},
        {"hit_lbowdrop", entry<hit_lbowdrop>},   {"hit_blbowdrop", entry<hit_blbowdrop>},
        {"hit_grabhold", entry<hit_rets>},       {"hit_grabfling", entry<hit_rets>},
        {"hit_gutpush", entry<hit_gutpush>},     {"hit_push", entry<hit_push>},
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

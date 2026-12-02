// LIFEBAR.ASM: damage scaling, shared health and a wrestler's death.
#include "game/sound_effects.h"
#include "game/lifebar.h"
#include "game/display.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "xlat/eq.h"
#include <algorithm>

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace L = eq::lifebar_asm;
struct {
    uint32_t meters, roster, rumble, multiplier, buddy, status, speed, clock, actual, modifiers;
    uint32_t flash, remaining, counter, convulsions, falls;
} health;
native::Probe shared("adjust_health: shared meter"), friendly("adjust_health: teammate damage"),
    combo_hit("adjust_health: combo damage"), amplified("adjust_health: damage multiplier"),
    mercy("adjust_health: last five pixels"), danger("adjust_health: danger flash"),
    counted("adjust_health: counted drone"), deferred("adjust_health: combo still running"),
    fall("adjust_health: fall back"), grounded("adjust_health: convulse"), held("adjust_health: head held"),
    killed("adjust_health: death flash");

int32_t signed_value(uint32_t v) { return static_cast<int32_t>(v); }

uint32_t match_modifier(gsp_t *c, uint32_t victim)
{
    unsigned group = 0;
    if (eight_on_one(c)) group = 4;
    else if (rd_word(c, health.buddy)) group = 5;
    else if (rd_word(c, health.rumble)) group = 6;
    else if (rd_word(c, health.status)) {
        const auto first_drone = health.roster + 2 * 32;
        while (group < eq::game::NUM_WRES - 2 && gsp_ld(c, first_drone + group * c->fs[1], 1)) ++group;
    }
    const auto column = rd_word(c, victim + P::PLYR_TYPE) == P::PTYPE_DRONE ? 0 : 16;
    return rd_word(c, health.modifiers + group * 32 + column);
}

uint32_t attack_damage(gsp_t *c, uint32_t delta, uint32_t victim, uint32_t attacker)
{
    const auto hitter = gsp_ld(c, victim + P::WHOHITME, 1);
    if (hitter && hitter == attacker) {
        if (rd_word(c, attacker + P::PLYR_SIDE) == rd_word(c, victim + P::PLYR_SIDE)) {
            native::hit(friendly);
            delta = eight_on_one(c) ? signed_value(delta) >> 1 : -1;
        }
        const auto count = rd_word(c, attacker + P::COMBO_COUNT);
        if (count) {
            native::hit(combo_hit);
            delta = std::min(signed_value(count - 10), -4);
            gsp_st(c, health.multiplier, 0, 0);
        } else {
            c->r[A9] = rd_word(c, health.multiplier);
            if (c->r[A9]) {
                native::hit(amplified);
                delta = signed_value(delta * (c->r[A9] + 1)) >> 1;
                c->r[A9] = 0;
                gsp_st(c, health.multiplier, 0, 0);
            }
        }
    }
    if (signed_value(delta) >= 0) return delta;
    return signed_value(gsp_zext(delta, c->fs[1]) * match_modifier(c, victim)) >> 8;
}

uint32_t new_life(gsp_t *c, uint32_t previous, uint32_t delta)
{
    const auto total = signed_value(previous + delta);
    if (total > 0) return std::min<uint32_t>(total, L::LIFE_MAX);
    if (total > -10 && signed_value(delta) <= -20) {
        native::hit(mercy);
        return 5;
    }
    return rd_word(c, health.status) ? 0 : L::LIFE_MAX;
}

void count_death(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = rd_word(c, health.actual);
    get_process_ptr(c);
    r[A13] = r[A0];
    if (rd_word(c, health.rumble) && signed_value(r[A1]) < 2) {
        r[A1] ^= 1;
        get_process_ptr(c);
        gsp_st(c, r[A0] + P::I_WILL_DIE, 0, 1);
    }
    r[A1] = rd_word(c, health.actual);
    if (signed_value(r[A1]) < 2) return;
    const auto flags = gsp_ld(c, r[A13] + P::STATUS_FLAGS, 1);
    if (flags & P::M_COUNTED_DEAD) return;
    native::hit(counted);
    gsp_st(c, r[A13] + P::STATUS_FLAGS, 1, flags | P::M_COUNTED_DEAD);
    r[A0] = gsp_ld(c, health.counter, 1);
    const auto left = r[A0] ? rd_word(c, health.remaining) : 0;
    if (left) {
        gsp_st(c, health.remaining, 0, left - 1);
        gsp_st(c, r[A0] + eq::mproc::PTIME, 0, 1);
    }
}

bool can_fall(uint32_t mode)
{
    switch (mode) {
    case P::MODE_NORMAL: case P::MODE_RUNNING: case P::MODE_INAIR: case P::MODE_INAIR2:
    case P::MODE_BOUNCING: case P::MODE_ONTURNBKL: case P::MODE_BLOCK: case P::MODE_DIZZY:
    case P::MODE_CLIMBTURNBKL: case P::MODE_HEADHOLD: return true;
    default: return false;
    }
}

bool finish_death(gsp_t *c)
{
    auto &r = c->r;
    count_death(c);
    r[A8] = gsp_ld(c, r[A13] + P::WHOHITME, 1);
    check_combo_meter(c);
    if (!(c->n ^ c->v) && (r[A0] = rd_word(c, r[A8] + P::COMBO_COUNT))) {
        native::hit(deferred);
        gsp_st(c, r[A5] + L::PLT_LIFE, 0, 1);
        gsp_st(c, r[A13] + P::I_WILL_DIE, 0, 1);
        return true;
    }
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x34}})) return false;
    const auto victim = r[A13];
    gsp_st(c, victim + P::ROLL_POS, 0, 0);
    r[A10] = gsp_ld(c, victim + P::WHOHITME, 1);
    const auto attack = r[A0] = rd_word(c, r[A10] + P::ATTACK_MODE);
    const auto mode = rd_word(c, victim + P::PLYRMODE);
    const bool skip_animation = attack == P::AMODE_BLBOWDROP || attack == P::AMODE_BSTOMP ||
        attack == P::AMODE_BUTTSTOMP || (attack == P::AMODE_BUZZ && mode != P::MODE_BLOCK) ||
        (rd_word(c, victim + P::STATUS_FLAGS) & (1u << P::B_DEAD_ANIM));
    bool set_dead = true;
    if (!skip_animation) {
        const auto index = rd_word(c, victim + P::WRESTLERNUM) * 32;
        r[A14] = mode;
        if (mode == P::MODE_DEAD || mode == P::MODE_ONGROUND) {
            native::hit(grounded);
            if (!call_cpp<change_anim1a>(c, {{A0, gsp_ld(c, health.convulsions + index, 1)}})) return false;
        } else if (can_fall(mode)) {
            native::hit(fall);
            if (!call_cpp<change_anim1a>(c, {{A0, gsp_ld(c, health.falls + index, 1)}})) return false;
            r[A2] = gsp_ld(c, victim + P::OBJ_XVEL, 1);
            if (signed_value(r[A2]) <= (2 << 16)) {
                r[A1] = rd_word(c, victim + P::OBJ_XPOSINT);
                const auto hitter = gsp_ld(c, victim + P::WHOHITME, 1);
                r[A0] = rd_word(c, hitter + P::OBJ_XPOSINT);
                r[A2] = signed_value(r[A1]) > signed_value(r[A0]) ? 2u << 16 : 0u - (2u << 16);
                gsp_st(c, victim + P::OBJ_XVEL, 1, r[A2]);
            }
            disable_hit_check(c);
            gsp_st(c, victim + P::PLYRMODE, 0, P::MODE_DEAD);
            return true;
        } else if (mode == P::MODE_HEADHELD) {
            native::hit(held);
            gsp_st(c, victim + P::I_WILL_DIE, 0, 3 * 60);
            set_dead = false;
        } else {
            for (auto velocity : {P::OBJ_XVEL, P::OBJ_ZVEL, P::OBJ_YVEL}) gsp_st(c, victim + velocity, 1, 0);
        }
    }
    if (set_dead) gsp_st(c, victim + P::PLYRMODE, 0, P::MODE_DEAD);
    disable_hit_check(c);
    return true;
}
} // namespace

void bind_health_adjustment(const Symbols &s)
{
    bind_sound_effects(s);
    bind_ladder_match(s);
    bind_life_data(s);
    bind_process_lists(s);
    bind_process_ptrs(s);
    bind_display_dma(s);
    health = {s("life_data"), s("process_ptrs"), s("royal_rumble"), s("DAM_MULT"), s("buddy_mode_on"), s("PSTATUS"),
        s("speed_adjustment"), s("PCNT"), s("__blk314#actual_plyrnum"), s("__blk314#damage_mod_table"), s("flash_obj"),
        s("wrestler_count"), s("wrestler_count_proc"), s("convulse_t"), s("fallbacks_t")};
}

bool adjust_health(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A1, A3, A4, A5, A8, A10, A13}) gsp_push(c,c->r[reg]);
    gsp_st(c, health.actual, 0, r[A1]);
    if (r[A1] == 1 && rd_word(c, health.rumble)) {
        native::hit(shared);
        r[A1] = 0;
    }
    const auto victim = r[A13] = gsp_ld(c, health.roster + r[A1] * 32, 1);
    r[A5] = health.meters + r[A1] * L::PLT_SIZE;
    r[A4] = rd_word(c, r[A5] + L::PLT_LIFE);
    const bool already_dead = signed_value(r[A0]) < 0 && rd_word(c, victim + P::PLYRMODE) == P::MODE_DEAD;
    bool dead = already_dead;
    if (!already_dead) {
        if (signed_value(r[A0]) < 0) r[A0] = attack_damage(c, r[A0], victim, r[A10]);
        r[A14] = gsp_ld(c, health.speed, 1);
        gsp_mpys(c, A14, A0);
        r[A0] = r[A1] = signed_value(r[A1]) >> 16;
        if (signed_value(r[A0]) < 0 && r[A10] == gsp_ld(c, victim + P::WHOHITME, 1)) {
            const auto statistic = r[A10] + P::DAMAGE_GIVEN;
            gsp_st(c, statistic, 0, rd_word(c, statistic) - r[A0]);
        }
        r[A3] = new_life(c, r[A4], r[A0]);
        gsp_st(c, r[A5] + L::PLT_LIFE, 0, r[A3]);
        r[A14] = rd_word(c, health.clock);
        gsp_st(c, victim + P::LAST_DAMAGE, 0, r[A14]);
        if (signed_value(r[A4]) > 30 && signed_value(r[A3]) <= 30 &&
            !has_teammate(c, victim, Teammates::any)) {
            native::hit(danger);
            GSP_NZ(c, health.flash);
            c->v = 0;
            if (!create(c, eq::game::FLASH_PID, health.flash)) return false;
            gsp_st(c, r[A0] + eq::mproc::PDATA, 1, r[A13]);
        }
        GSP_NZ(c, r[A3]);
        c->v = 0;
        dead = r[A3] == 0;
        if (dead && !finish_death(c)) return false;
    }
    if (dead) {
        native::hit(killed);
        flash_wrestling_screen(c, FlashColor::red);
    }
    for (int reg : {A13, A10, A8, A5, A4, A3, A1}) c->r[reg]=gsp_pop(c);
    c->c = dead;
    return true;
}

bool register_health_adjustment(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_health_adjustment(s);
    const auto entry = s("adjust_health");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(entry, [](gsp_t *c) { return adjust_health(c) ? returns(c) : 1; }, "adjust_health")) {
        error = "cannot register health adjustment";
        return false;
    }
    return true;
}
} // namespace wwf::game

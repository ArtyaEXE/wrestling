// REACT1.ASM: resolve one wrestler's strike and apply the damage left by its reaction.
#include "game/wrestler_hit.h"
#include "game/combat_rules.h"
#include "game/award_icons.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/reactions.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
struct {
    uint32_t clock, values, offense, defense, pending, move_dir;
    uint32_t reactions, turnbuckle, any_hits, multiplier, bonus, first_attack;
} a;
native::Probe rejected("wrestler_hit: rejected run"), accepted("wrestler_hit: accepted"),
    recent("wrestler_hit: recent damage"), capped("wrestler_hit: special damage cap"),
    blocked("wrestler_hit: blocked"), risk("wrestler_hit: risk bonus"), turn("wrestler_hit: turnbuckle"),
    first("wrestler_hit: first hit"), hurt("wrestler_hit: applies damage");

bool start_hit_message(gsp_t *c, uint32_t id, uint32_t entry, const ProcessLocals &saved, unsigned depth)
{
    const auto owner = Process(c).base;
    return spawn_process(c, owner, id, entry, saved) || create_child_with_diagnostics(c, owner, id, entry, saved, depth);
}

uint32_t scaled_damage(gsp_t *c, uint32_t attacker, uint32_t victim, uint32_t mode)
{
    auto row = a.values + mode * 32;
    const auto last = rd_word(c, victim + P::LAST_DAMAGE);
    if (last && int32_t(rd_word(c, a.clock) - last) <= 50) {
        native::hit(recent);
        row += 16;
    }
    auto damage = rd_word(c, row);
    const auto limit = rd_word(c, attacker + P::NEXT_DAMAGE);
    if (damage && limit) {
        const auto deadline = rd_long(c, attacker + P::SPECIAL_DAMAGE_TIME);
        if (int32_t(rd_long(c, a.clock)) <= int32_t(deadline) && int32_t(limit) <= int32_t(damage)) {
            native::hit(capped);
            damage = limit;
        }
        wr_word(c, attacker + P::NEXT_DAMAGE, 0);
    }
    const auto factor = [&](uint32_t who, uint32_t table) {
        const auto modifier = rd_word(c, table + rd_word(c, who + P::WRESTLERNUM) * 16);
        return gsp_zext(256 + modifier, c->fs[1]);
    };
    const auto amount = combat::scaled_strike(damage, factor(attacker, a.offense), factor(victim, a.defense));
    return gsp_sub(c, 0, static_cast<uint32_t>(amount), 0);
}

bool prepare_damage(gsp_t *c, uint32_t attacker, uint32_t victim, uint32_t mode)
{
    auto &r = c->r;
    r[A0] = scaled_damage(c, attacker, victim, mode);
    const bool guard = combat::guard_stops(rd_word(c, victim + P::PLYRMODE), mode);
    if (guard && r[A0]) {
        native::hit(blocked);
        r[A0] = uint32_t(-1);
    }
    if (!guard && r[A0] && (r[A1] = rd_word(c, attacker + P::RISK))) {
        native::hit(risk);
        const auto request = r[A1] & 0x8000 ? UINT32_MAX : 0u;
        if (request) wr_word(c, a.multiplier, 4);
        wr_word(c, a.any_hits, 1);
        if (c->running_slice == GSP_DIRECT_TASK) {
            const auto saved = current_process_locals(c);
            if (!start_hit_message(c, 0, a.bonus, {attacker, saved.a9, request, saved.a11}, 3)) return false;
        } else {
            for (int reg : {A0, A8, A10}) gsp_push(c, r[reg]);
            r[A8] = attacker;
            r[A10] = request;
            r[A0] = 1;
            if (!create(c, 0, a.bonus)) return false;
            for (int reg : {A10, A8, A0}) r[reg] = gsp_pop(c);
        }
    }
    if (guard || r[A0]) wr_word(c, attacker + P::RISK, 0);
    r[A1] = 0;
    wr_word(c, victim + P::RISK, 0);
    wr_word(c, a.pending, r[A0]);
    return true;
}

bool react(gsp_t *c, uint32_t mode)
{
    auto &r = c->r;
    r[A14] = rd_word(c, r[A13] + P::PLYRMODE);
    if (!gsp_sub(c, r[A14], P::MODE_ONTURNBKL, 0)) {
        r[A14] = mode;
        if (mode != P::AMODE_PUPPET && mode != P::AMODE_PUPPET2 &&
            mode != P::AMODE_PUPPET_HDGRAB && mode != P::AMODE_HITCHECK) {
            native::hit(turn);
            gsp_sub(c, mode, P::AMODE_HITCHECK, 0);
            r[A1] = a.turnbuckle;
            set_result_flags(c, r[A1]);
            return call_cpp<react_ontbukl>(c);
        }
    }
    r[A0] = mode;
    r[A1] = rd_long(c, gsp_add(c, mode * 32, a.reactions, 0));
    set_result_flags(c, r[A1]);
    return react_dispatch(c, r[A1]);
}

bool first_hit_award(gsp_t *c)
{
    auto &r = c->r;
    native::hit(first);
    if (c->running_slice == GSP_DIRECT_TASK) {
        const auto saved = current_process_locals(c);
        grant_award(c, saved.a10, eq::game::FIRST_HIT_AWD, AwardScope::round);
        if (!start_hit_message(c, eq::game::MESSAGE_PID, a.first_attack, saved, 1)) return false;
    } else {
        save_register(c, r[A0]);
        save_register(c, r[A10]);
        if (!call_cpp<add_round_icons>(c, {{A0, r[A10]}, {A10, eq::game::FIRST_HIT_AWD}})) return false;
        r[A10] = restore_register(c);
        r[A0] = restore_register(c);
        save_register(c, r[A10]);
        if (!create(c, eq::game::MESSAGE_PID, a.first_attack)) return false;
        r[A10] = restore_register(c);
    }
    wr_word(c, a.multiplier, 2);
    r[A14] = 1;
    wr_word(c, a.any_hits, 1);
    return true;
}
}

bool wrestler_hit(gsp_t *c)
{
    auto &r = c->r;
    const auto attacker = r[A10], victim = r[A13];
    r[A14] = rd_word(c, attacker + P::ATTACK_MODE);
    if (!gsp_sub(c, r[A14], P::AMODE_RUN, 0)) {
        if (!call_cpp<check_running_hit>(c)) return false;
        if (!c->c) { native::hit(rejected); return true; }
    }
    native::hit(accepted);
    wr_long(c, victim + P::WHOHITME, attacker);
    wr_long(c, attacker + P::WHOIHIT, victim);
    if (!call_cpp<react_hit_stuff>(c)) return false;
    wr_long(c, attacker + P::LAST_HIT_TIME, rd_long(c, a.clock));
    wr_word(c, a.move_dir, 0);
    const auto mode = rd_word(c, attacker + P::ATTACK_MODE);
    if (!prepare_damage(c, attacker, victim, mode) || !react(c, mode)) return false;

    // The reaction can cancel or replace both pending damage and the victim's movement.
    r[A0] = rd_word(c, a.pending);
    if (r[A0]) {
        native::hit(hurt);
        const auto pending = r[A0];
        auto delta = c->fe[1] ? gsp_sext(pending, c->fs[1]) : gsp_zext(pending, c->fs[1]);
        gsp_sub(c, pending, uint32_t(-2), 0);
        if ((c->n ^ c->v) || c->z) {
            r[A14] = rd_word(c, a.any_hits);
            if (!r[A14]) {
                r[A14] = rd_word(c, r[A13] + P::PLYRMODE);
                if (gsp_sub(c, r[A14], P::MODE_BLOCK, 0)) {
                    save_register(c, pending);
                    if (!first_hit_award(c)) return false;
                    delta = restore_register(c);
                }
            }
        }
        set_result_flags(c, delta);
        if (!apply_strike_health(c, rd_word(c, r[A13] + P::PLYRNUM), r[A10], delta)) return false;
    }
    r[A0] = rd_word(c, a.move_dir);
    set_result_flags(c, r[A0]);
    wr_word(c, r[A13] + P::MOVE_DIR, r[A0]);
    return true;
}

bool register_wrestler_hit(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_award_icons(s);
    bind_health_adjustment(s);
    a = {s("PCNT"), s("damage_values"), s("offense_mods"), s("defense_mods"),
         s("hit_damage_pending"), s("new_victim_movedir"), s("__blk256#hit_table"), s("hit_ontbukl"),
         s("any_hits"), s("DAM_MULT"), s("BONUS_MESS"), s("FIRSTATT_MESS")};
    const auto entry = s("wrestler_hit");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry, 1, [](gsp_t *c){ return wrestler_hit(c) ? returns(c) : 1; }, "wrestler_hit")) {
        error = "cannot register wrestler_hit";
        return false;
    }
    return true;
}
}

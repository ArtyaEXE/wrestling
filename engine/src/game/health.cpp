// LIFEBAR.ASM: damage scaling, shared health and a wrestler's death.
#include "game/fighter_motion.h"
#include "game/sound_effects.h"
#include "game/lifebar.h"
#include "game/training.h"
#include "game/private_coop.h"
#include "game/display.h"
#include "game/combat_rules.h"
#include "game/damage_rules.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "game/reactions.h"
#include "xlat/eq.h"
#include <algorithm>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace L = eq::lifebar_asm;
struct {
    uint32_t meters, roster, rumble, multiplier, buddy, status, speed, clock, actual;
    uint32_t flash, remaining, counter;
} health;
native::Probe shared("adjust_health: shared meter"), friendly("adjust_health: teammate damage"),
    combo_hit("adjust_health: combo damage"), amplified("adjust_health: damage multiplier"),
    mercy("adjust_health: last five pixels"), danger("adjust_health: danger flash"),
    counted("adjust_health: counted drone"), deferred("adjust_health: combo still running"),
    fall("adjust_health: fall back"), grounded("adjust_health: convulse"), held("adjust_health: head held"),
    killed("adjust_health: death flash"), direct_strike("adjust_health: strike without a CPU stack frame");

int32_t signed_value(uint32_t v) { return static_cast<int32_t>(v); }

uint32_t match_modifier(gsp_t *c, uint32_t victim)
{
    using combat::MatchDamageGroup;
    auto group = MatchDamageGroup::no_drones;
    if (eight_on_one(c)) group = MatchDamageGroup::eight_on_one;
    else if (rd_word(c, health.buddy)) group = MatchDamageGroup::buddy;
    else if (rd_word(c, health.rumble)) group = MatchDamageGroup::rumble;
    else if (rd_word(c, health.status)) {
        const auto first_drone = health.roster + 2 * 32;
        unsigned drones = 0;
        while (drones < eq::game::NUM_WRES - 2 && load_wrestler_at_slot(c, first_drone + drones * c->fs[1])) ++drones;
        group = static_cast<MatchDamageGroup>(drones);
    }
    return combat::match_damage_factor(group, fighter_word(c, victim, FighterWord::control_type) == P::PTYPE_DRONE);
}

int32_t attack_damage(gsp_t *c, int32_t delta, uint32_t victim, uint32_t attacker)
{
    const auto hitter = load_field(c, victim + P::WHOHITME, 1);
    if (hitter && hitter == attacker) {
        if (fighter_word(c, attacker, FighterWord::team) == fighter_word(c, victim, FighterWord::team)) {
            native::hit(friendly);
            delta = eight_on_one(c) ? delta >> 1 : -1;
        }
        const auto count = rd_word(c, attacker + P::COMBO_COUNT);
        if (count) {
            native::hit(combo_hit);
            delta = std::min(signed_value(count - 10), -4);
            store_field(c, health.multiplier, 0, 0);
        } else {
            const auto multiplier = rd_word(c, health.multiplier);
            c->r[A9] = multiplier;
            if (multiplier) {
                native::hit(amplified);
                delta = combat::amplified_damage(delta, multiplier);
                c->r[A9] = 0;
                store_field(c, health.multiplier, 0, 0);
            }
        }
    }
    if (delta >= 0) return delta;
    return combat::match_damage(gsp_zext(delta, c->fs[1]), match_modifier(c, victim));
}

uint32_t count_death(gsp_t *c, uint32_t player)
{
    auto &r = c->r;
    r[A1] = player;
    const auto fighter = read_process_ptr(c, player);
    r[A13] = r[A0] = fighter;
    if (rd_word(c, health.rumble) && signed_value(player) < 2) {
        const auto partner = player ^ 1;
        r[A1] = partner;
        const auto other = read_process_ptr(c, partner);
        r[A0] = other;
        store_field(c, other + P::I_WILL_DIE, 0, 1);
    }
    r[A1] = player;
    if (signed_value(player) < 2) return fighter;
    const auto flags = load_field(c, fighter + P::STATUS_FLAGS, 1);
    if (flags & P::M_COUNTED_DEAD) return fighter;
    native::hit(counted);
    store_field(c, fighter + P::STATUS_FLAGS, 1, flags | P::M_COUNTED_DEAD);
    // The AI teammate falls like any wrestler, but he is not an opponent: the counter and the queue stay.
    if (coop_cpu_teammate && player == coop_ally_slot) return fighter;
    const auto counter = load_field(c, health.counter, 1);
    r[A0] = counter;
    const auto left = counter ? rd_word(c, health.remaining) : 0;
    if (left) {
        store_field(c, health.remaining, 0, left - 1);
        set_process_ticks(c, counter, 1, c->fs[0]);
    }
    return fighter;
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

bool start_death_animation(gsp_t *c, uint32_t fighter, ImpactAnimation impact, unsigned caller_slots)
{
    const auto script = fighter_impact_animation(c, fighter, impact);
    c->r[A0] = script;
    return start_fighter_animation(c, fighter, script, AnimationStart::restart, nullptr, caller_slots + 1);
}

bool finish_death(gsp_t *c, uint32_t player, uint32_t meter, unsigned caller_slots)
{
    auto &r = c->r;
    const auto victim = count_death(c, player);
    const auto attacker = r[A8] = load_field(c, victim + P::WHOHITME, 1);
    if (combo_available(c, attacker) && (r[A0] = rd_word(c, attacker + P::COMBO_COUNT))) {
        native::hit(deferred);
        store_field(c, meter + L::PLT_LIFE, 0, 1);
        store_field(c, victim + P::I_WILL_DIE, 0, 1);
        return true;
    }
    if (!play_fixed_sound(c, 0x34, caller_slots)) return false;
    store_field(c, victim + P::ROLL_POS, 0, 0);
    const auto hitter = load_field(c, victim + P::WHOHITME, 1);
    r[A10] = hitter;
    const auto attack = r[A0] = fighter_word(c, hitter, FighterWord::attack_mode);
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    const bool skip_animation = attack == P::AMODE_BLBOWDROP || attack == P::AMODE_BSTOMP ||
        attack == P::AMODE_BUTTSTOMP || (attack == P::AMODE_BUZZ && mode != P::MODE_BLOCK) ||
        (rd_word(c, victim + P::STATUS_FLAGS) & (1u << P::B_DEAD_ANIM));
    bool set_dead = true;
    if (!skip_animation) {
        r[A14] = mode;
        if (mode == P::MODE_DEAD || mode == P::MODE_ONGROUND) {
            native::hit(grounded);
            if (!start_death_animation(c, victim, ImpactAnimation::hit_on_ground, caller_slots)) return false;
        } else if (can_fall(mode)) {
            native::hit(fall);
            if (!start_death_animation(c, victim, ImpactAnimation::fall_back, caller_slots)) return false;
            const auto velocity = load_field(c, victim + P::OBJ_XVEL, 1);
            r[A2] = velocity;
            if (signed_value(velocity) <= (2 << 16)) {
                const auto x = rd_word(c, victim + P::OBJ_XPOSINT);
                const auto current_hitter = load_field(c, victim + P::WHOHITME, 1);
                const auto hit_x = rd_word(c, current_hitter + P::OBJ_XPOSINT);
                r[A1] = x;
                r[A0] = hit_x;
                const auto rebound = signed_value(x) > signed_value(hit_x) ? 2u << 16 : 0u - (2u << 16);
                store_field(c, victim + P::OBJ_XVEL, 1, r[A2] = rebound);
            }
            disable_hit_check(c, hitter);
            store_field(c, victim + P::PLYRMODE, 0, P::MODE_DEAD);
            return true;
        } else if (mode == P::MODE_HEADHELD) {
            native::hit(held);
            store_field(c, victim + P::I_WILL_DIE, 0, 3 * 60);
            set_dead = false;
        } else {
            for (auto velocity : {P::OBJ_XVEL, P::OBJ_ZVEL, P::OBJ_YVEL}) store_field(c, victim + velocity, 1, 0);
        }
    }
    if (set_dead) store_field(c, victim + P::PLYRMODE, 0, P::MODE_DEAD);
    disable_hit_check(c, hitter);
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
    bind_impact_animations(s);
    health = {s("life_data"), s("process_ptrs"), s("royal_rumble"), s("DAM_MULT"), s("buddy_mode_on"), s("PSTATUS"),
        s("speed_adjustment"), s("PCNT"), s("__blk314#actual_plyrnum"), s("flash_obj"),
        s("wrestler_count"), s("wrestler_count_proc")};
}

namespace {
std::optional<bool> apply_health(gsp_t *c, uint32_t player, uint32_t attacker, int32_t damage,
                                 bool caller_has_return_slot)
{
    auto &r = c->r;
    r[A10] = attacker;
    store_field(c, health.actual, 0, player);
    auto meter_player = player;
    if (player == 1 && rd_word(c, health.rumble)) {
        native::hit(shared);
        meter_player = 0;
    }
    const auto victim = load_wrestler_at_slot(c, health.roster + meter_player * 32);
    const auto meter = health.meters + meter_player * L::PLT_SIZE;
    const auto previous = rd_word(c, meter + L::PLT_LIFE);
    const bool already_dead = damage < 0 && fighter_word(c, victim, FighterWord::mode) == P::MODE_DEAD;
    bool warn = false;
    uint32_t life = 0;
    r[A0] = damage;
    r[A1] = meter_player;
    if (!already_dead) {
        if (damage < 0) damage = attack_damage(c, damage, victim, attacker);
        const auto speed = gsp_sext(load_field(c, health.speed, 1), c->fs[1]);
        const auto change = combat::change_health(previous, damage, speed, rd_word(c, health.status) != 0);
        r[A0] = r[A1] = change.delta;
        if (change.delta < 0 && attacker == load_field(c, victim + P::WHOHITME, 1)) {
            const auto statistic = attacker + P::DAMAGE_GIVEN;
            store_field(c, statistic, 0, rd_word(c, statistic) - change.delta);
        }
        if (change.spared) native::hit(mercy);
        life = training_match() ? L::LIFE_MAX : change.life;
        store_field(c, meter + L::PLT_LIFE, 0, life);
        r[A14] = rd_word(c, health.clock);
        store_field(c, victim + P::LAST_DAMAGE, 0, r[A14]);
        warn = signed_value(previous) > 30 && life <= 30 && !has_teammate(c, victim, Teammates::any);
        if (life && !warn) {
            r[A1] = player;
            set_result_flags(c, life);
            c->c = 0;
            if (!caller_has_return_slot) native::hit(direct_strike);
            return false;
        }
    }

    // Only the diagnostic and legacy animation effects need to observe the historical call depth.
    const unsigned caller_slots = caller_has_return_slot ? 7 : 8;
    const auto saved_a3 = r[A3], saved_a4 = r[A4], saved_a5 = r[A5], saved_a8 = r[A8], saved_owner = r[A13];
    r[A4] = previous;
    r[A5] = meter;
    r[A13] = victim;
    if (!already_dead) r[A3] = life;
    if (warn) {
        native::hit(danger);
        set_result_flags(c, health.flash);
        // On pool exhaustion, CREATE reports the saved A10 from the original health frame.
        const auto child = create_child_with_diagnostics(c, victim, eq::game::FLASH_PID, health.flash,
                                                         current_process_locals(c), caller_slots, attacker);
        if (!child) return std::nullopt;
        store_field(c, *child + eq::mproc::PDATA, 1, victim);
    }
    const bool dead = life == 0;
    if (!already_dead) {
        set_result_flags(c, life);
        if (dead && !finish_death(c, player, meter, caller_slots)) return std::nullopt;
    }
    if (dead) {
        native::hit(killed);
        flash_wrestling_screen(c, FlashColor::red);
    }
    r[A13] = saved_owner;
    r[A10] = attacker;
    r[A8] = saved_a8;
    r[A5] = saved_a5;
    r[A4] = saved_a4;
    r[A3] = saved_a3;
    r[A1] = player;
    c->c = dead;
    return dead;
}

} // namespace

bool adjust_health(gsp_t *c)
{
    return apply_health(c, c->r[A1], c->r[A10], signed_value(c->r[A0]), true).has_value();
}

bool apply_strike_health(gsp_t *c, uint32_t player, uint32_t attacker, int32_t damage)
{
    return apply_health(c, player, attacker, damage, false).has_value();
}

std::optional<bool> apply_environment_damage(gsp_t *c, uint32_t player, int32_t damage)
{
    return apply_health(c, player, 0, damage, false);
}

bool register_health_adjustment(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_health_adjustment(s);
    const auto entry = s("adjust_health");
    if (!error.empty()) return false;
    if (!register_native_entry(entry, [](gsp_t *c) { return adjust_health(c) ? returns(c) : 1; }, "adjust_health")) {
        error = "cannot register health adjustment";
        return false;
    }
    return true;
}
} // namespace wwf::game

// Charge-button processes from BAM, BRET, DOINK, RAZOR and SHAWN.
#include "game/charge_moves.h"
#include "game/sound_effects.h"
#include "game/switch_input.h"
#include "game/fighter_motion.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
namespace S = eq::sound_h;
enum Move { neckbreaker, bret_kick, rake, doink_kick, slashes, suplex, count };
struct Charge {
    uint32_t wake, attack, running, button, wrestler, sound, extra_sound;
};
std::array<Charge, count> moves;
uint32_t roster, facing_table, prcslp, cooldown_wake;
native::Probe held("charge: button still held"), released("charge: released too soon"),
    ignored("charge: moving away"), queued("charge: special move queued");

bool moving_away(const MoveInputCheck &check, uint32_t fighter)
{
    const auto move_direction = check.read_word(fighter + P::MOVE_DIR, A1);
    const auto facing = check.read_word(fighter + P::NEW_FACING_DIR, A0);
    const auto bit = check.read_long(facing_table + facing * 32);
    const bool away = ((move_direction >> (bit & 31)) & 1u) != 0;
    check.publish(A0, bit);
    check.flags(bit);
    check.carry_flag(away);
    check.zero_flag(!away);
    return away;
}

bool can_release(gsp_t *c, const MoveInputCheck &check, uint32_t fighter, Move id)
{
    const bool check_mode_first = id == neckbreaker || id == slashes;
    if (check_mode_first && check.animation_locked(fighter, A14)) return false;
    if (check.read_word(fighter + P::GETUP_TIME, A0)) return false;
    const auto mode = check.read_word(fighter + P::PLYRMODE, A0);
    for (auto blocked : {P::MODE_HEADHELD, P::MODE_HEADHOLD, P::MODE_ONGROUND, P::MODE_DEAD})
        if (check.equal(mode, blocked)) return false;
    const bool flying_kick = id == bret_kick || id == doink_kick;
    if (flying_kick) {
        const auto slot = fighter_target(c, fighter, TargetField::slot);
        check.publish(A0, slot);
        check.flags(slot);
        const auto opponent = check.read_wrestler(roster + slot * 32);
        const auto state = check.read_word(opponent + P::PLYRMODE, A0);
        if (check.equal(state, P::MODE_ONGROUND) || check.equal(state, P::MODE_DEAD)) return false;
    }
    if (!check_mode_first && check.animation_locked(fighter, A14)) return false;
    if (flying_kick && moving_away(check, fighter)) { native::hit(ignored); return false; }
    return true;
}

template<Move Id>
int reset_charge(gsp_t *c)
{
    const MoveInputCheck check(c);
    check.publish(A14, 0);
    check.zero_flag(true);
    check.write_word(Process(c).base + P::SM_USRW1, 0);
    return sleep(c, prcslp, 1, moves[Id].wake);
}

template<Move Id>
int charge_tick(gsp_t *c)
{
    const auto &move = moves[Id];
    const MoveInputCheck check(c);
    const auto fighter = resume_input_window(c).fighter;
    const auto process = Process(c).base;
    const auto counter = process + P::SM_USRW1;
    const auto ticks = check.add(rd_word(c, counter), 1);
    check.publish(A14, ticks);
    check.write_word(counter, ticks);
    const auto buttons = check.read_word(fighter + P::BUT_VAL_CUR, A0);
    const bool still_held = (buttons & (1u << move.button)) != 0;
    check.zero_flag(!still_held);
    if (still_held) {
        native::hit(held);
        return sleep(c, prcslp, 1, move.wake);
    }
    const auto held_ticks = static_cast<int32_t>(check.read_word(counter, A14));
    if (check.below(held_ticks, 100)) { native::hit(released); return reset_charge<Id>(c); }
    if (!can_release(c, check, fighter, Id)) return reset_charge<Id>(c);

    auto attack = move.attack;
    if (move.running) {
        const auto mode = check.read_word(fighter + P::PLYRMODE, A0);
        if (check.equal(mode, P::MODE_RUNNING)) attack = move.running;
    }
    check.publish(A14, attack);
    check.write_long(fighter + P::SPECIAL_MOVE_ADDR, attack);
    native::hit(queued);
    if (!play_move_sound(c, move.wrestler, move.sound)) return 1;
    if (move.extra_sound && !play_move_sound(c, move.wrestler, move.extra_sound)) return 1;
    if constexpr (Id == bret_kick || Id == doink_kick) {
        // SETMODE in the watcher uses its own process, while the move is queued on A8.
        check.set_mode_if_alive(process, P::MODE_INAIR);
    }
    if constexpr (Id == neckbreaker) {
        constexpr auto cooldown = 3 * eq::display::TSEC;
        check.flags(cooldown);
        return sleep(c, prcslp, cooldown, cooldown_wake);
    }
    return reset_charge<Id>(c);
}
}

bool register_charge_moves(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_sound_effects(s);
    roster = s("process_ptrs"); facing_table = s("mv_tbl"); prcslp = s("PRCSLP");
    cooldown_wake = s("BAM::DONE2?212.wake");
    moves = {{
        {s("BAM::__blk210.loop1.wake"), s("bam_neckbreaker2_anim"), s("bam_neckbreaker_run_anim"), G::PLAYER_SPUNCH_BIT, S::W_BAMBAM, S::GRABHOLD_T1, S::GRABHOLD_T2},
        {s("BRET::__blk196.loop1.wake"), s("hrt_flying_kick_anim"), 0, G::PLAYER_SKICK_BIT, S::W_BRET, S::FLYKICK_T1, S::FLYKICK_T2},
        {s("BRET::__blk201.loop1.wake"), s("hrt_rake_face_anim"), 0, G::PLAYER_PUNCH_BIT, S::W_BRET, S::UPRCUT_T1, S::UPRCUT_T2},
        {s("DOINK::__blk329.loop1.wake"), s("dnk_flying_kick_anim"), 0, G::PLAYER_SKICK_BIT, S::W_DOINK, S::FLYKICK_T1, S::FLYKICK_T2},
        {s("RAZOR::__blk198.loop1.wake"), s("rzr_repeat_slash_anim"), 0, G::PLAYER_PUNCH_BIT, S::W_RAZOR, S::KICK_T2, 0},
        {s("SHAWN::__blk296.loop1.wake"), s("shn_gsuplex_anim"), s("shn_gsuplex_run_anim"), G::PLAYER_PUNCH_BIT, S::W_SHAWN, S::KICK_T1, S::KICK_T2}
    }};
    struct Entry { const char *name; gsp_native_fn start, tick; };
    const Entry entries[] = {
        {"bam_charge_neckbreaker", reset_charge<neckbreaker>, charge_tick<neckbreaker>},
        {"hrt_charge_flying_kick", reset_charge<bret_kick>, charge_tick<bret_kick>},
        {"hrt_charge_face_rake", reset_charge<rake>, charge_tick<rake>},
        {"dnk_charge_flykick", reset_charge<doink_kick>, charge_tick<doink_kick>},
        {"rzr_charge_slashes", reset_charge<slashes>, charge_tick<slashes>},
        {"shn_charge_suplex", reset_charge<suplex>, charge_tick<suplex>}
    };
    const auto direction = s("ck_ignore_a8");
    if (!error.empty()) return false;
    for (unsigned i = 0; i < count; ++i) {
        const auto &entry = entries[i];
        if (!register_native_entry(s(entry.name), entry.start, entry.name) ||
            !register_native_entry(moves[i].wake, entry.tick, entry.name)) {
            error = std::string("cannot register charge process ") + entry.name;
            return false;
        }
    }
    if (!register_native_entry(cooldown_wake, reset_charge<neckbreaker>, "neckbreaker cooldown") ||
        !register_native_entry(direction, [](gsp_t *c) {
            moving_away(MoveInputCheck(c), resume_input_window(c).fighter);
            return returns(c);
        }, "ck_ignore_a8")) {
        error = "cannot register charge recovery or direction check";
        return false;
    }
    return true;
}
}

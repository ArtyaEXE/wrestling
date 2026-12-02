// Charge-button processes from BAM, BRET, DOINK, RAZOR and SHAWN.
#include "game/charge_moves.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include <array>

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

uint32_t load_word(gsp_t *c, uint32_t address, unsigned reg)
{
    c->r[reg] = rd_word(c, address);
    set_result_flags(c, c->r[reg]);
    return c->r[reg];
}

bool moving_away(gsp_t *c)
{
    auto &r = c->r;
    load_word(c, r[A8] + P::MOVE_DIR, A1);
    load_word(c, r[A8] + P::NEW_FACING_DIR, A0);
    r[A0] = gsp_ld(c, facing_table + r[A0] * 32, 1);
    set_result_flags(c, r[A0]);
    c->c = (r[A1] >> (r[A0] & 31)) & 1;
    c->z = !c->c;
    return c->c;
}

bool uninterruptible(gsp_t *c)
{
    const auto mode = load_word(c, c->r[A8] + P::ANIMODE, A14);
    c->z = !(mode & (1u << eq::anim::MODE_UNINT_BIT));
    return !c->z;
}

bool can_release(gsp_t *c, Move id)
{
    auto &r = c->r;
    const bool check_mode_first = id == neckbreaker || id == slashes;
    if (check_mode_first && uninterruptible(c)) return false;
    if (load_word(c, r[A8] + P::GETUP_TIME, A0)) return false;
    const auto mode = load_word(c, r[A8] + P::PLYRMODE, A0);
    for (auto blocked : {P::MODE_HEADHELD, P::MODE_HEADHOLD, P::MODE_ONGROUND, P::MODE_DEAD})
        if (gsp_sub(c, mode, blocked, 0) == 0) return false;
    const bool flying_kick = id == bret_kick || id == doink_kick;
    if (flying_kick) {
        const auto slot = load_word(c, r[A8] + P::CLOSEST_NUM, A0);
        const auto opponent = gsp_ld(c, roster + slot * 32, 1);
        const auto state = load_word(c, opponent + P::PLYRMODE, A0);
        if (!gsp_sub(c, state, P::MODE_ONGROUND, 0) || !gsp_sub(c, state, P::MODE_DEAD, 0)) return false;
    }
    if (!check_mode_first && uninterruptible(c)) return false;
    if (flying_kick && moving_away(c)) { native::hit(ignored); return false; }
    return true;
}

template<Move Id>
int reset_charge(gsp_t *c)
{
    c->r[A14] = 0;
    c->z = 1;
    gsp_st(c, c->r[A13] + P::SM_USRW1, 0, 0);
    return sleep(c, prcslp, 1, moves[Id].wake);
}

template<Move Id>
int charge_tick(gsp_t *c)
{
    const auto &move = moves[Id];
    auto &r = c->r;
    const auto counter = r[A13] + P::SM_USRW1;
    r[A14] = gsp_add(c, rd_word(c, counter), 1, 0);
    gsp_st(c, counter, 0, r[A14]);
    load_word(c, r[A8] + P::BUT_VAL_CUR, A0);
    c->z = !(r[A0] & (1u << move.button));
    if (!c->z) {
        native::hit(held);
        return sleep(c, prcslp, 1, move.wake);
    }
    gsp_sub(c, load_word(c, counter, A14), 100, 0);
    if (c->n ^ c->v) { native::hit(released); return reset_charge<Id>(c); }
    if (!can_release(c, Id)) return reset_charge<Id>(c);

    r[A14] = move.attack;
    if (move.running) {
        const auto mode = load_word(c, r[A8] + P::PLYRMODE, A0);
        if (!gsp_sub(c, mode, P::MODE_RUNNING, 0)) r[A14] = move.running;
    }
    gsp_st(c, r[A8] + P::SPECIAL_MOVE_ADDR, 1, r[A14]);
    native::hit(queued);
    if (!play_move_sound(c, move.wrestler, move.sound)) return 1;
    if (move.extra_sound && !play_move_sound(c, move.wrestler, move.extra_sound)) return 1;
    if constexpr (Id == bret_kick || Id == doink_kick) {
        // SETMODE in the watcher uses its own process, while the move is queued on A8.
        save_register(c, r[A0]);
        if (gsp_sub(c, rd_word(c, r[A13] + P::PLYRMODE), P::MODE_DEAD, 0))
            gsp_st(c, r[A13] + P::PLYRMODE, 0, P::MODE_INAIR);
        r[A0] = restore_register(c);
    }
    if constexpr (Id == neckbreaker) {
        constexpr auto cooldown = 3 * eq::display::TSEC;
        set_result_flags(c, cooldown);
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
        if (!gsp_native_register_entry(s(entry.name), entry.start, entry.name) ||
            !gsp_native_register_entry(moves[i].wake, entry.tick, entry.name)) {
            error = std::string("cannot register charge process ") + entry.name;
            return false;
        }
    }
    if (!gsp_native_register_entry(cooldown_wake, reset_charge<neckbreaker>, "neckbreaker cooldown") ||
        !gsp_native_register_entry(direction, [](gsp_t *c) { moving_away(c); return returns(c); }, "ck_ignore_a8")) {
        error = "cannot register charge recovery or direction check";
        return false;
    }
    return true;
}
}

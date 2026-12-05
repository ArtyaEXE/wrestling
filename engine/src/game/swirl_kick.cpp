#include "game/fighter_motion.h"
#include "game/swirl_kick.h"
#include "game/announcer_queue.h"
#include "game/headhold_moves.h"
#include "game/lifebar.h"
#include "game/move_sequence.h"
#include "game/sound_effects.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sound_h;
struct Swirl { MoveSequence sequence; };
Swirl move = {{"shn_swirl_speedkick", {G::J_DOWN, G::J_TOWARD, G::B_KICK}, {0, G::J_UP | G::J_DOWN, G::J_ALL}, 60,
    {"SHAWN::__blk199.lp0.wake", "SHAWN::lp?201.wake", "SHAWN::lp?203.wake", "SHAWN::lp?205.wake", "SHAWN::DONE2?208.wake"}}};
uint32_t speedkick, flying_kick, launch, land, pcnt;
native::Probe blocked("swirl: blocked"), frozen("swirl: frozen"), held("swirl: reversal"), knee("swirl: knee"), normal("swirl: kick");

int gate(gsp_t *c, const Swirl &m, uint32_t fighter)
{
    const MoveInputCheck check(c);
    return check.read_word(fighter + P::GETUP_TIME, A0) ? m.sequence.restart(c) : m.sequence.listen(c);
}
int finish(gsp_t *c, const Swirl &m, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (check.animation_locked(fighter)) { native::hit(blocked); return m.sequence.restart(c); }
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    check.publish(A0, mode);
    if (check.equal(mode, P::MODE_DEAD)) { native::hit(blocked); return m.sequence.restart(c); }
    if (check.equal(mode, P::MODE_HEADHOLD)) {
        if (!stop_move_sound(c)) return 1;
        if (check.read_word(fighter + P::IMMOBILIZE_TIME, A14)) { native::hit(frozen); return m.sequence.restart(c); }
        const auto target = rd_long(c, fighter + P::WHOIHIT);
        const Process task(c);
        check.publish(A0, target);
        wr_word(c, target + P::DELAY_METER, 6 * 60);
        wr_long(c, task.base + P::SPECIAL_DAMAGE_TIME, check.add(rd_long(c, pcnt), 20));
        wr_word(c, task.base + P::NEXT_DAMAGE, eq::damage::D_FLYKICK / 2);
        check.publish(A14, flying_kick);
        wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, flying_kick);
        if (!check.equal(fighter_word(c, task.base, FighterWord::mode), P::MODE_DEAD))
            set_fighter_word(c, task.base, FighterWord::mode, P::MODE_INAIR);
        if (!play_move_sound(c, S::W_SHAWN, S::FLYKICK_T1) || !play_move_sound(c, S::W_SHAWN, S::FLYKICK_T2)) return 1;
        native::hit(knee);
        return sleep(c, m.sequence.prcslp, 5, launch);
    }
    if (check.equal(mode, P::MODE_HEADHELD)) {
        if (check.read_word(fighter + P::I_WILL_DIE, A14) || check.read_word(fighter + P::IMMOBILIZE_TIME, A14))
            return m.sequence.restart(c);
        native::hit(held);
        if (!announce_hold_reversal(c) || !show_move_reversal(c, fighter)) return 1;
        set_hold_target(c, fighter, P::WHOHITME);
    }
    if (check.read_word(fighter + P::IMMOBILIZE_TIME, A14)) { native::hit(frozen); return m.sequence.restart(c); }
    if (!stop_move_sound(c)) return 1;
    check.publish(A14, speedkick);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, speedkick);
    if (!play_move_sound(c, S::W_SHAWN, S::KICK_T1) || !play_move_sound(c, S::W_SHAWN, S::KICK_T2)) return 1;
    native::hit(normal);
    return m.sequence.recover(c, 20);
}
int lift(gsp_t *c)
{
    constexpr uint32_t upward_velocity = 0x40000;
    const MoveInputCheck check(c);
    check.flags(upward_velocity);
    wr_long(c, resume_input_window(c).fighter + P::OBJ_YVEL, upward_velocity);
    return sleep(c, move.sequence.prcslp, 20, land);
}
}
bool register_swirl_kick(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_reversal_voice(s);
    bind_reversal_message(s);
    pcnt = s("PCNT");
    speedkick = s("shn_super_speedkick_anim"); flying_kick = s("shn_flying_kick_anim");
    launch = s("SHAWN::DONE2?212.wake1"); land = s("SHAWN::DONE2?212.wake2");
    if (!ThreeEdgeInput<move, gate, finish>::bind(s)) return false;
    if (!register_native_entry(launch, lift, move.sequence.entry) ||
        !register_native_entry(land, [](gsp_t *c){ return gate(c, move, resume_input_window(c).fighter); }, move.sequence.entry)) {
        error = "cannot register flying knee recovery"; return false;
    }
    return true;
}
}

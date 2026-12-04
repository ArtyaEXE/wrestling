#include "game/swirl_kick.h"
#include "game/announcer_queue.h"
#include "game/headhold_moves.h"
#include "game/lifebar.h"
#include "game/move_sequence.h"
#include "game/sound_effects.h"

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
    c->r[A0] = rd_word(c, fighter + P::GETUP_TIME);
    set_result_flags(c, c->r[A0]);
    return c->r[A0] ? m.sequence.restart(c) : m.sequence.listen(c);
}
uint32_t fighter_word(gsp_t *c, uint32_t fighter, uint32_t field)
{
    c->r[A14] = rd_word(c, fighter + field);
    set_result_flags(c, c->r[A14]);
    return c->r[A14];
}
int finish(gsp_t *c, const Swirl &m, uint32_t fighter)
{
    auto &r = c->r;
    r[A0] = rd_word(c, fighter + P::ANIMODE);
    set_result_flags(c, r[A0]);
    c->z = !(r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) { native::hit(blocked); return m.sequence.restart(c); }
    r[A0] = rd_word(c, fighter + P::PLYRMODE);
    if (!gsp_sub(c, r[A0], P::MODE_DEAD, 0)) { native::hit(blocked); return m.sequence.restart(c); }
    if (!gsp_sub(c, r[A0], P::MODE_HEADHOLD, 0)) {
        if (!call_cpp<stop_endless_sound>(c)) return 1;
        if (fighter_word(c, fighter, P::IMMOBILIZE_TIME)) { native::hit(frozen); return m.sequence.restart(c); }
        r[A0] = rd_long(c, fighter + P::WHOIHIT);
        wr_word(c, r[A0] + P::DELAY_METER, 6 * 60);
        wr_long(c, r[A13] + P::SPECIAL_DAMAGE_TIME, gsp_add(c, rd_long(c, pcnt), 20, 0));
        wr_word(c, r[A13] + P::NEXT_DAMAGE, eq::damage::D_FLYKICK / 2);
        r[A14] = flying_kick;
        wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, flying_kick);
        if (gsp_sub(c, rd_word(c, r[A13] + P::PLYRMODE), P::MODE_DEAD, 0)) wr_word(c, r[A13] + P::PLYRMODE, P::MODE_INAIR);
        if (!play_move_sound(c, S::W_SHAWN, S::FLYKICK_T1) || !play_move_sound(c, S::W_SHAWN, S::FLYKICK_T2)) return 1;
        native::hit(knee);
        return sleep(c, m.sequence.prcslp, 5, launch);
    }
    if (!gsp_sub(c, r[A0], P::MODE_HEADHELD, 0)) {
        if (fighter_word(c, fighter, P::I_WILL_DIE) || fighter_word(c, fighter, P::IMMOBILIZE_TIME)) return m.sequence.restart(c);
        native::hit(held);
        if (!announce_hold_reversal(c) || !call_cpp<show_hold_reversal>(c)) return 1;
        set_hold_target(c, fighter, P::WHOHITME);
    }
    if (fighter_word(c, fighter, P::IMMOBILIZE_TIME)) { native::hit(frozen); return m.sequence.restart(c); }
    if (!call_cpp<stop_endless_sound>(c)) return 1;
    r[A14] = speedkick;
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, speedkick);
    if (!play_move_sound(c, S::W_SHAWN, S::KICK_T1) || !play_move_sound(c, S::W_SHAWN, S::KICK_T2)) return 1;
    native::hit(normal);
    return m.sequence.recover(c, 20);
}
int lift(gsp_t *c)
{
    c->r[A0] = 0x40000;
    set_result_flags(c, c->r[A0]);
    wr_long(c, c->r[A8] + P::OBJ_YVEL, c->r[A0]);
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
    if (!gsp_native_register_entry(launch, lift, move.sequence.entry) ||
        !gsp_native_register_entry(land, [](gsp_t *c){ return gate(c, move, resume_input_window(c).fighter); }, move.sequence.entry)) {
        error = "cannot register flying knee recovery"; return false;
    }
    return true;
}
}

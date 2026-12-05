#include "game/fighter_motion.h"
#include "game/taunt.h"
#include "game/circle_input.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
CircleSequence circle = {"std_taunt",
    {G::J_UP,G::J_UP_TOWARD,G::J_TOWARD,G::J_DOWN_TOWARD,G::J_DOWN,G::J_DOWN_AWAY,G::J_AWAY,G::J_UP_AWAY},
    G::B_BLOCK, {"DOINK::__blk295.lp0.wake", "DOINK::lp?298.wake", "DOINK::lp?300.wake", "DOINK::lp?302.wake",
    "DOINK::lp?304.wake", "DOINK::lp?306.wake", "DOINK::lp?308.wake", "DOINK::lp?310.wake", "DOINK::lp?312.wake"}};
uint32_t table, sucide;
native::Probe drone("taunt: drone"), block("taunt: block mode"), released("taunt: block released"),
    dead("taunt: dead opponent"), played("taunt: played");
int start(gsp_t *c)
{
    const MoveInputCheck check(c);
    if (check.read_word(resume_input_window(c).fighter + P::PLYR_TYPE, A14)) {
        native::hit(drone);
        return die(c, sucide);
    }
    return circle.restart(c);
}
bool blocking(gsp_t *c, uint32_t fighter)
{
    return MoveInputCheck(c).equal(fighter_word(c, fighter, FighterWord::mode), P::MODE_BLOCK);
}
int gate(gsp_t *c, uint32_t fighter)
{
    if (!blocking(c, fighter)) { native::hit(block); return circle.restart(c); }
    return circle.listen(c);
}
bool held(gsp_t *c, uint32_t fighter)
{
    const MoveInputCheck check(c);
    const bool blocking_button = (check.read_word(fighter + P::BUT_VAL_CUR, A14) & (G::B_BLOCK >> 4)) != 0;
    check.zero_flag(!blocking_button);
    if (!blocking_button) native::hit(released);
    return blocking_button;
}
int finish(gsp_t *c, uint32_t fighter)
{
    if (!held(c, fighter) || !blocking(c, fighter)) return circle.restart(c);
    const MoveInputCheck check(c);
    const auto opponent = opponent_mode(c, fighter);
    check.publish(A0, opponent);
    if (check.equal(opponent, P::MODE_DEAD)) { native::hit(dead); return circle.restart(c); }
    const auto row = check.add(fighter_word(c, fighter, FighterWord::character) * 32, table);
    if (!restart_animation_from_input_task(c, fighter, rd_long(c, row))) return 1;
    constexpr uint32_t risk = 0x8000 + 12 * 60;
    check.publish(A0, risk);
    check.flags(risk);
    wr_word(c, fighter + P::RISK, risk);
    native::hit(played);
    return die(c, sucide);
}
}
bool register_taunt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_ptrs(s);
    table = s("__blk295#taunt_tbl");
    sucide = s("SUCIDE");
    return CircleInput<circle, start, gate, held, finish>::bind(s, std::make_index_sequence<8>{});
}
}

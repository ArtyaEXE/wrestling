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
    c->r[A14] = rd_word(c, resume_input_window(c).fighter + P::PLYR_TYPE);
    set_result_flags(c, c->r[A14]);
    if (c->r[A14]) { native::hit(drone); return die(c, sucide); }
    return circle.restart(c);
}
bool blocking(gsp_t *c, uint32_t fighter)
{
    return !gsp_sub(c, rd_word(c, fighter + P::PLYRMODE), P::MODE_BLOCK, 0);
}
int gate(gsp_t *c, uint32_t fighter)
{
    if (!blocking(c, fighter)) { native::hit(block); return circle.restart(c); }
    return circle.listen(c);
}
bool held(gsp_t *c, uint32_t fighter)
{
    c->r[A14] = rd_word(c, fighter + P::BUT_VAL_CUR);
    set_result_flags(c, c->r[A14]);
    c->z = !(c->r[A14] & (G::B_BLOCK >> 4));
    if (c->z) native::hit(released);
    return !c->z;
}
int finish(gsp_t *c, uint32_t fighter)
{
    auto &r = c->r;
    if (!held(c, fighter) || !blocking(c, fighter)) return circle.restart(c);
    r[A0] = opponent_mode(c, fighter);
    if (!gsp_sub(c, r[A0], P::MODE_DEAD, 0)) { native::hit(dead); return circle.restart(c); }
    r[A8] = r[A13];
    r[A13] = fighter;
    const auto row = gsp_add(c, gsp_sll(c, rd_word(c, fighter + P::WRESTLERNUM), 5), table, 0);
    r[A0] = rd_long(c, row);
    set_result_flags(c, r[A0]);
    if (!call_cpp<change_anim1a>(c)) return 1;
    std::swap(r[A13], r[A8]);
    r[A0] = 0x8000 + 12 * 60;
    set_result_flags(c, r[A0]);
    wr_word(c, r[A8] + P::RISK, r[A0]);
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

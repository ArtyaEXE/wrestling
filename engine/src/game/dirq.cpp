// MAIN.ASM: frame interrupt and the cabinet switch samples taken at its start.
#include "game/dirq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t state, dip, coins, players, secondary, last, older, cursor, bottom;
} switches;
native::Probe new_switch("switch_stack: a switch newly closed"), full_stack("switch_stack: the stack full");
}

bool sample_switch_stack(gsp_t *c)
{
    auto &r = c->r;
    auto coin_mask = r[A1]; // In diagnostic mode MAIN keeps the mask supplied by its caller.
    if (static_cast<int32_t>(rd_word(c, switches.state)) >= 0) {
        const auto dip = native::in_word(c, native::kInDip, rd_long(c, switches.dip));
        coin_mask = (dip << 4) | 0xffefu;
    }
    const auto coins = native::in_word(c, native::kInCoins, rd_long(c, switches.coins)) & coin_mask;
    const auto players = native::in_word(c, native::kInSwitch, rd_long(c, switches.players));
    const auto sample = gsp_sll(c, coins, 16) | (players & 0xffffu) | 0x6600ffffu;
    native::in_word(c, native::kInSwitch2, rd_long(c, switches.secondary)); // The board is read even though MAIN discards it.
    const auto last = rd_long(c, switches.last), older = rd_long(c, switches.older);
    wr_long(c, switches.older, last);
    wr_long(c, switches.last, sample);
    r[A0] = sample;
    r[A1] = last;
    auto &edges = r[A2];
    edges = older & last & ~sample;
    GSP_NZ(c, older);
    c->z = edges == 0;
    c->v = 0;
    if (!edges) return true;

    native::hit(new_switch);
    auto &cursor = r[A3];
    cursor = rd_long(c, switches.cursor);
    while (edges) {
        if (!gsp_sub(c, cursor, switches.bottom, 0)) {
            native::hit(full_stack);
            return true; // A partial batch has written words, but MAIN only publishes a complete batch.
        }
        unsigned bit = 31;
        while (!(edges & (1u << bit))) --bit;
        edges &= ~(1u << bit);
        r[A0] = 31 - bit;
        r[A1] = bit;
        cursor -= c->fs[0];
        gsp_st(c, cursor, 0, bit);
    }
    c->n = c->v = c->c = 0;
    c->z = 1;
    wr_long(c, switches.cursor, cursor);
    return true;
}

bool register_frame_interrupt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    switches = {s("GAMSTATE"), s("_dipswitch_addr"), s("_coin_addr"), s("_switch_addr"), s("_switch2_addr"),
                s("swtemp1"), s("swtemp2"), s("swstack_p"), s("swstackbot")};
    const auto sample = s("switch_stack");
    if (!error.empty()) return false;
    if (!gsp_native_register(sample, 1, [](gsp_t *c) { sample_switch_stack(c); return returns(c); }, "switch_stack")) {
        error = "cannot register switch_stack";
        return false;
    }
    return true;
}
} // namespace wwf::game

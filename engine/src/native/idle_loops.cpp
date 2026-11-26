// Processes that mostly have nothing to do in a tick: their "nothing" path natively (the check, then the sleep);
// anything to do goes on in the original.
#include "native/native.h"
#include "game/held_controls.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t PRCSLP_A = 0xFF818480u;

// ATTRACT.ASM the high score tables' button waits (WAIT_ON_THOSE_BUTS(_I), MORE_WAITING(_I), laid out alike): SLEEP
// 1 a tick until a button (JUST_WAIT: the original) or the counter (a10 / a8) runs out (on: the original).
template <uint32_t TOP, int REG, uint32_t JUST>
bool attract_wait_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == TOP + 0x50) goto wake;
    if (at == TOP + 0x80) goto r;
    for (;;) {
        LEAF_BLK(TOP, 2);
        c->r[A0] = mov(c, 1);                                       // SLEEP 1
        call_original(c, PRCSLP_A, TOP + 0x50);
        return false;
    wake:
        LEAF_BLK(TOP + 0x50, 1);
        game::poll_held_controls(c);
    r:
        LEAF_BLK(TOP + 0x80, 1);
        if (!c->z) {
            continue_original(c, JUST);
            return false;
        }
        LEAF_BLK(TOP + 0x90, 1);
        if (--c->r[REG] == 0) break;                                // dsjs
    }
    continue_original(c, TOP + 0xA0);
    return false;
}
template <uint32_t TOP, int REG, uint32_t JUST, uint32_t AT>
bool attract_wait_entry(gsp_t *c, Blocks &blk) { return attract_wait_at<TOP, REG, JUST>(c, blk, AT); }
#define ATTRACT_WAIT(T, R, J)                                                                                        \
    {T, leaf_entry<attract_wait_entry<T, R, J, T>>}, {T + 0x50, leaf_entry<attract_wait_entry<T, R, J, T + 0x50>>},   \
        {T + 0x80, leaf_entry<attract_wait_entry<T, R, J, T + 0x80>>}

// ATTRACT.ASM WAIT_110: spin until the word at b1 is not negative (the DCS logo's explosion waits for it).
constexpr uint32_t WAIT_110 = 0xFF8D9FC0u;
bool wait_110(gsp_t *c, Blocks &blk)
{
    for (;;) {
        LEAF_BLK(WAIT_110, 2);
        c->r[18] = mov_ld(c, c->r[17], 1);                          // move *b1,b2,L
        if (!c->n) break;
    }
    continue_original(c, 0xFF8D9FE0u);
    return false;
}

}  // namespace

bool register_idle_loops(const SymbolLookup &sym, std::string &error)
{
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{WAIT_110, leaf_entry<wait_110>},
                                   ATTRACT_WAIT(0xFF8CFF60u, A10, 0xFF8D03F0u),
                                   ATTRACT_WAIT(0xFF8D02F0u, A8, 0xFF8D03F0u),
                                   ATTRACT_WAIT(0xFF8D08C0u, A10, 0xFF8D0D50u),
                                   ATTRACT_WAIT(0xFF8D0C50u, A8, 0xFF8D0D50u)}) {
        if (!gsp_native_register(addr, 1, fn, "idle processes")) {
            error = "cannot register idle process";
            return false;
        }
    }
    return true;
}

}  // namespace wwf::native

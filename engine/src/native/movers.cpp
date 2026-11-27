// LIFEBAR.ASM legacy bonus slides and meter monitoring.
#include "native/native.h"
#include "game/lifebar.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t PRCSLP_A = 0xFF818480u;
constexpr uint32_t ON = 0xFF99CAA0u, ON_R = 0xFF99CAE0u, ON_WAKE = 0xFF99CB30u, ON_END = 0xFF99CB50u;
constexpr uint32_t OFF = 0xFF99CBC0u, OFF_R = 0xFF99CC10u, OFF_WAKE = 0xFF99CC60u, OFF_END = 0xFF99CC80u;

Probe p_mv_on("MOVE_IT_ON: a tick"), p_mv_off("MOVE_IT_OFF: a tick");

// SLEEPK 1 with a3 kept on the a12 stack, then (at the wake) a3 back: "move a3,-*a12,1 / movk 1,a0 / calla PRCSLP".
bool sleep_a3(gsp_t *c, uint32_t wake)
{
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, c->r[A3]);
    c->r[A0] = 1;
    call_original(c, PRCSLP_A, wake);
    return false;
}
// The wake block: a3 back, dsjs a3. True: again.
bool wake_a3(gsp_t *c)
{
    c->r[A3] = mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    return --c->r[A3] != 0;
}

constexpr uint32_t ON_END_WAKE = 0xFF99CBA0u;
bool move_off_at(gsp_t *c, Blocks &blk, uint32_t at);
bool move_on_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == ON_WAKE) goto wake;
    if (at == ON_END) goto end;
    if (at == ON_END_WAKE) goto end_wake;
    for (;;) {
        hit(p_mv_on);
        LEAF_BLK(ON, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x200, 1);                 // PDATA+100H
        if (!game::call_cpp<game::move_message_parts>(c)) return false;
        LEAF_BLK(ON_R, 3);
        return sleep_a3(c, ON_WAKE);
    wake:
        LEAF_BLK(ON_WAKE, 2);
        if (!wake_a3(c)) break;
    }
end:
    LEAF_BLK(ON_END, 2);                                            // SLEEP 50
    c->r[A0] = mov(c, 50);
    call_original(c, PRCSLP_A, ON_END_WAKE);
    return false;
end_wake:
    LEAF_BLK(ON_END_WAKE, 1);
    c->r[A3] = mov(c, 0x18);                                        // ZIP_SPEED, then MOVE_IT_OFF
    return move_off_at(c, blk, OFF);
}
bool move_off_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == OFF_WAKE) goto wake;
    for (;;) {
        hit(p_mv_off);
        LEAF_BLK(OFF, 3);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x220, 1);                 // PDATA+120H
        c->r[A0] = gsp_sla(c, c->r[A0], 1);
        if (!game::call_cpp<game::move_message_parts>(c)) return false;
        LEAF_BLK(OFF_R, 3);
        return sleep_a3(c, OFF_WAKE);
    wake:
        LEAF_BLK(OFF_WAKE, 2);
        if (!wake_a3(c)) break;
    }
    continue_original(c, OFF_END);
    return false;
}
// The meter watcher's #loop (a10 = player, a11 = the opponent the meter shows): every 10 ticks (SLOOP), if his closest
// opponent changed and the shown one is dead or LATENCY ticks passed since the last rewire: #rewire (rewire_meter:
// the original). Otherwise #no: sleep again.
namespace mw {
constexpr uint32_t LOOP = 0xFF98E110u, R1 = 0xFF98E150u, B2 = 0xFF98E1A0u, R2 = 0xFF98E1E0u, B3 = 0xFF98E230u,
                   REWIRE = 0xFF98E2D0u, NO = 0xFF98E410u, PRCLSP_A = 0xFF818490u, PCNT_A = 0x010F22A0u,
                   LAST_REWIRE = 0x011640C0u;
}
Probe p_mw("meter watcher: a check"), p_mw_rewire("meter watcher: rewire (the original)");
bool meter_watch_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace mw;
    switch (at) {
    case LOOP: break;
    case R1: goto r1;
    case B2: goto b2;
    case R2: goto r2;
    case B3: goto b3;
    case NO: goto no;
    default: return false;
    }
    hit(p_mw);
    LEAF_BLK(LOOP, 2);
    c->r[A1] = mov(c, c->r[A10]);
    if (!call_leaf(c, R1, get_process_ptr)) return false;
r1:
    LEAF_BLK(R1, 4);
    c->r[A6] = mov(c, c->r[A0]);
    c->r[A1] = mov_ld(c, c->r[A6] + 0x3A0, 0);                      // CLOSEST_NUM
    gsp_sub(c, c->r[A1], c->r[A11], 0);
    if (c->z) goto no;
b2:
    LEAF_BLK(B2, 2);
    c->r[A1] = mov(c, c->r[A11]);
    if (!call_leaf(c, R2, get_process_ptr)) return false;
r2:
    LEAF_BLK(R2, 3);
    c->r[A14] = mov_ld(c, c->r[A0] + 0x5C0, 0);                     // PLYRMODE
    gsp_sub(c, c->r[A14], 9, 0);                                    // MODE_DEAD
    if (c->z) goto rewire;
b3:
    LEAF_BLK(B3, 5);
    c->r[A0] = mov_ld(c, PCNT_A, 1);
    c->r[A1] = mov_ld(c, LAST_REWIRE, 1);
    c->r[A1] = gsp_add(c, c->r[A1], 0x1A, 0);                       // LATENCY
    gsp_sub(c, c->r[A0], c->r[A1], 0);
    if (is_le(c)) goto no;
rewire:
    hit(p_mw_rewire);
    continue_original(c, REWIRE);
    return false;
no:
    LEAF_BLK(NO, 3);
    c->r[A0] = 10;                                                  // movk
    c->r[A7] = mov(c, LOOP);
    c->pc = PRCLSP_A;                                               // jauc PRCLSP
    return false;
}
template <uint32_t A>
bool meter_watch_entry(gsp_t *c, Blocks &blk) { return meter_watch_at(c, blk, A); }

template <uint32_t A>
bool on_entry(gsp_t *c, Blocks &blk) { return move_on_at(c, blk, A); }
template <uint32_t A>
bool off_entry(gsp_t *c, Blocks &blk) { return move_off_at(c, blk, A); }

}  // namespace

bool register_movers(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"MOVE_IT_ON", ON},
        {"MOVE_IT_OFF", OFF}, {"PRCSLP", PRCSLP_A}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("LIFEBAR.ASM (movers) is not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {ON, leaf_entry<on_entry<ON>>},           {ON_WAKE, leaf_entry<on_entry<ON_WAKE>>},
        {ON_END, leaf_entry<on_entry<ON_END>>},   {ON_END_WAKE, leaf_entry<on_entry<ON_END_WAKE>>},
        {OFF, leaf_entry<off_entry<OFF>>},        {OFF_WAKE, leaf_entry<off_entry<OFF_WAKE>>},
        {mw::LOOP, leaf_entry<meter_watch_entry<mw::LOOP>>}, {mw::R1, leaf_entry<meter_watch_entry<mw::R1>>},
        {mw::B2, leaf_entry<meter_watch_entry<mw::B2>>}, {mw::R2, leaf_entry<meter_watch_entry<mw::R2>>},
        {mw::B3, leaf_entry<meter_watch_entry<mw::B3>>}, {mw::NO, leaf_entry<meter_watch_entry<mw::NO>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "LIFEBAR movers (a loop or its wake)")) {
            error = "cannot register native LIFEBAR movers";
            return false;
        }
    return true;
}

}  // namespace wwf::native

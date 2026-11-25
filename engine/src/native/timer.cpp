// WRESTLE2.ASM get_live_bits and update_timer for their callers outside the clock (LIFEBAR.ASM). The match clock
// process itself is plain C++ now: src/game/match_timer.cpp.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t UPDATE_TIMER = 0xFF8442E0u, GET_LIVE_BITS = 0xFF846660u;
constexpr uint32_t MATCH_TIME = 0x010F4250u, PROCESS_PTRS = 0x010F2A60u, DIGIT_TBL = 0xFF844C90u;
constexpr uint32_t PDATA = 0x100, OCTRL = 0xF0, PLYRMODE = 0x5C0, PLYR_SIDE = 0x5B0, STATUS_FLAGS = 0xB50,
                   MODE_DEAD = 9, NUM_WRES = 7;
Probe p_lb_zombie("get_live_bits: a zombie counts"), p_lb_t1("get_live_bits: team 1"), p_lb_t2("get_live_bits: team 2");

// -> a0 = bit 0: team 0 has a live member, bit 1: team 1.
bool get_live_bits(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GET_LIVE_BITS, 4);
    push_regs(c, {A1, A2, A3});
    c->r[A0] = NUM_WRES;                                            // movk
    c->r[A1] = mov(c, PROCESS_PTRS);
    c->r[A3] = 0;
    c->z = 1;
    do {
        LEAF_BLK(0xFF8466D0u, 2);                                   // #lp1
        c->r[A2] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        if (c->z) goto nxt1;
        LEAF_BLK(0xFF8466F0u, 3);
        c->r[A14] = mov_ld(c, c->r[A2] + PLYRMODE, 0);
        gsp_sub(c, c->r[A14], MODE_DEAD, 0);
        if (c->z) {
            LEAF_BLK(0xFF846740u, 3);
            c->r[A14] = mov_ld(c, c->r[A2] + STATUS_FLAGS, 0);
            c->z = !((c->r[A14] >> 3) & 1);                         // B_ZOMBIE
            if (c->z) goto nxt1;
            hit(p_lb_zombie);
        }
        LEAF_BLK(0xFF846780u, 2);                                   // #live
        c->r[A14] = mov_ld(c, c->r[A2] + PLYR_SIDE, 0);
        if (c->z) {
            hit(p_lb_t1);
            LEAF_BLK(0xFF8467B0u, 2);
            c->r[A3] |= 1;
            c->z = c->r[A3] == 0;
        } else {
            hit(p_lb_t2);
            LEAF_BLK(0xFF8467F0u, 1);                               // #t2
            c->r[A3] |= 2;
            c->z = c->r[A3] == 0;
        }
    nxt1:
        LEAF_BLK(0xFF846820u, 1);                                   // #nxt1: dsj
    } while (--c->r[A0] != 0);
    LEAF_BLK(0xFF846830u, 3);
    c->r[A0] = mov(c, c->r[A3]);
    pop_regs(c, {A3, A2, A1});
    leaf_rets(c);
    return true;
}

// The digit images from match_time (10's into PDATA+20h's object, 1's into PDATA's).
bool update_timer(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(UPDATE_TIMER, 7);
    c->r[A0] = mov_ld(c, MATCH_TIME, 0);
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A0] = gsp_add(c, c->r[A0], DIGIT_TBL, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 1);
    c->r[A8] = mov_ld(c, c->r[A13] + PDATA + 0x20, 1);
    c->r[A1] = mov_ld(c, c->r[A8] + OCTRL, 0);
    if (!call_leaf(c, 0xFF8443D0u, change_image)) return false;
    LEAF_BLK(0xFF8443D0u, 1);
    c->r[A0] = mov_ld(c, MATCH_TIME + 0x10, 0);
    LEAF_BLK(0xFF844400u, 6);                                       // #ok2
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A0] = gsp_add(c, c->r[A0], DIGIT_TBL, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 1);
    c->r[A8] = mov_ld(c, c->r[A13] + PDATA, 1);
    c->r[A1] = mov_ld(c, c->r[A8] + OCTRL, 0);
    if (!call_leaf(c, 0xFF8444C0u, change_image)) return false;
    LEAF_BLK(0xFF8444C0u, 1);
    leaf_rets(c);
    return true;
}

}  // namespace

bool register_timer(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"update_timer", UPDATE_TIMER}, {"get_live_bits", GET_LIVE_BITS}, {"match_time", MATCH_TIME},
        {"process_ptrs", PROCESS_PTRS}, {"digit_tbl", DIGIT_TBL}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("WRESTLE2.ASM (update_timer, get_live_bits) is not laid out as expected: ") + name;
            return false;
        }
    if (!register_leaves(sym, error, {{"update_timer", UPDATE_TIMER, leaf_entry<update_timer>},
                                      {"get_live_bits", GET_LIVE_BITS, leaf_entry<get_live_bits>}}))
        return false;
    return true;
}

}  // namespace wwf::native

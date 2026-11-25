// WRESTLE2.ASM slide_offscr: the getup meter process while its meter is off the screen (#offscr_loop, SLEEPK 1 each
// tick): every 11th tick the meter's three objects are slid toward OFFSCR_X (#set_x), and the meter comes out
// (#onscr: still the original's) once the wrestler a10 has a GETUP_TIME, is not dead, nobody is comboing him, his
// DELAY_METER is over, and he is not low on life (unless flung). get_health is called in the original (a native
// int entry there), with a native continuation at its return.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t OFFSCR_LOOP = 0xFF837FF0u, R_HEALTH = 0xFF8381A0u, CONT = 0xFF838250u, R_SLEEP = 0xFF838290u,
                   ONSCR = 0xFF8382A0u, SET_X = 0xFF8387A0u, GET_HEALTH = 0xFF98FFA0u, PRCSLP_A = 0xFF818480u;
constexpr uint32_t OFFSCR_X = 0x00DD0000u, METER_X0 = 0x00C70000u, IPTR_FRAME = 0x100, OXVAL = 0x80,
                   WHOHITME = 0x4E0, COMBO_COUNT = 0xAF0, DELAY_METER = 0xAD0, PLYRMODE = 0x5C0, PLYRNUM = 0x580,
                   GETUP_TIME = 0x460, MODE_DEAD = 9, FLUNG_TIME = 0x78;

Probe p_g_wait("slide_offscr: between updates"), p_g_upd("slide_offscr: update (slide off)"),
    p_g_combo("slide_offscr: being comboed"), p_g_delay("slide_offscr: DELAY_METER"),
    p_g_dead("slide_offscr: dead"), p_g_low("slide_offscr: low on life"), p_g_flung("slide_offscr: low, flung: out"),
    p_g_out("slide_offscr: getting up: out (the original)"), p_g_none("slide_offscr: no getup");

// #set_x (callr; a9 = 0: the left meter, x negated): the meter's three objects move a quarter of the way to a0.
bool set_x(gsp_t *c, Blocks &blk, uint32_t ret)
{
    gsp_push(c, ret);
    LEAF_BLK(SET_X, 2);
    c->r[A9] = mov(c, c->r[A9]);
    if (c->z) {
        LEAF_BLK(0xFF8387C0u, 1);
        c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);                      // neg
    }
    LEAF_BLK(0xFF8387D0u, 8);                                       // #p22
    c->r[A0] = gsp_add(c, c->r[A0], METER_X0, 0);
    c->r[A14] = mov(c, c->r[A13]);
    c->r[A14] = gsp_add(c, c->r[A14], IPTR_FRAME, 0);
    c->r[A8] = mov_ld(c, c->r[A14], 1);
    c->r[A1] = mov_ld(c, c->r[A8] + OXVAL, 1);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
    c->r[A0] = gsp_sra(c, c->r[A0], 2);
    c->r[A1] = 2;                                                   // movk 3-1
    do {
        LEAF_BLK(0xFF838890u, 5);                                   // #lp
        c->r[A8] = mov_ld(c, c->r[A14], 1);
        c->r[A14] += c->fs[1];
        c->r[A2] = mov_ld(c, c->r[A8] + OXVAL, 1);
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
        gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A2]);
    } while (--c->r[A1] != 0);
    LEAF_BLK(0xFF838900u, 1);
    leaf_rets(c);
    return true;
}

bool slide_offscr_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case OFFSCR_LOOP: break;
    case R_HEALTH: goto r_health;
    case R_SLEEP:
        LEAF_BLK(R_SLEEP, 1);                                       // jruc #offscr_loop
        break;
    default: return false;
    }
    LEAF_BLK(OFFSCR_LOOP, 2);                                       // #offscr_loop
    c->r[A11] = mov(c, c->r[A11]);
    if (!c->z) {
        hit(p_g_wait);
        LEAF_BLK(0xFF838010u, 2);
        c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);
        goto cont;
    }
    hit(p_g_upd);
    LEAF_BLK(0xFF838030u, 2);                                       // #update
    c->r[A0] = mov(c, OFFSCR_X);
    if (!set_x(c, blk, 0xFF838080u)) return false;
    LEAF_BLK(0xFF838080u, 3);
    c->r[A0] = mov_ld(c, c->r[A10] + WHOHITME, 1);
    c->r[A14] = mov_ld(c, c->r[A0] + COMBO_COUNT, 0);
    if (!c->z) {
        hit(p_g_combo);
        goto cont;
    }
    LEAF_BLK(0xFF8380D0u, 2);
    c->r[A14] = mov_ld(c, c->r[A10] + DELAY_METER, 0);
    if (!c->z) {
        hit(p_g_delay);
        goto cont;
    }
    LEAF_BLK(0xFF838100u, 3);
    c->r[A14] = mov_ld(c, c->r[A10] + PLYRMODE, 0);
    gsp_sub(c, c->r[A14], MODE_DEAD, 0);
    if (c->z) {
        hit(p_g_dead);
        goto cont;
    }
    LEAF_BLK(0xFF838150u, 2);
    c->r[A1] = mov_ld(c, c->r[A10] + PLYRNUM, 0);
    call_original(c, GET_HEALTH, R_HEALTH);                         // calla get_health
    return false;
r_health:
    LEAF_BLK(R_HEALTH, 2);
    gsp_sub(c, c->r[A0], 20, 0);
    if (!is_gt(c)) {
        hit(p_g_low);
        LEAF_BLK(0xFF8381D0u, 3);
        c->r[A14] = mov_ld(c, c->r[A10] + GETUP_TIME, 0);
        gsp_sub(c, c->r[A14], FLUNG_TIME, 0);
        if (c->z) {
            hit(p_g_flung);
            continue_original(c, ONSCR);
            return false;
        }
    }
    LEAF_BLK(0xFF838220u, 2);                                       // #norm
    c->r[A14] = mov_ld(c, c->r[A10] + GETUP_TIME, 0);
    if (!c->z) {
        hit(p_g_out);
        continue_original(c, ONSCR);
        return false;
    }
    hit(p_g_none);
cont:
    LEAF_BLK(CONT, 2);                                              // #cont: SLEEPK 1
    c->r[A0] = 1;                                                   // movk
    call_original(c, PRCSLP_A, R_SLEEP);
    return false;
}

template <uint32_t A>
bool slide_offscr_entry(gsp_t *c, Blocks &blk)
{
    return slide_offscr_at(c, blk, A);
}

}  // namespace

bool register_getup_meter(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"__blk224#offscr_loop", OFFSCR_LOOP}, {"__blk224#cont", CONT}, {"__blk224#onscr", ONSCR},
        {"__blk224#set_x", SET_X}, {"get_health", GET_HEALTH}, {"PRCSLP", PRCSLP_A}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("WRESTLE2.ASM (slide_offscr) is not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {OFFSCR_LOOP, leaf_entry<slide_offscr_entry<OFFSCR_LOOP>>},
        {R_HEALTH, leaf_entry<slide_offscr_entry<R_HEALTH>>},
        {R_SLEEP, leaf_entry<slide_offscr_entry<R_SLEEP>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "slide_offscr (the loop, or a return into it)")) {
            error = "cannot register native slide_offscr entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native

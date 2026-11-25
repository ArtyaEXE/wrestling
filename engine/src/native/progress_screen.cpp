// Legacy implementations of progress screen, background animation and transitions.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg {
    A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP,
    B0, B1, B2, B3, B4, B5, B6, B7, B8, B9, B10, B11, B12, B13
};

constexpr uint32_t SUCIDE_A = 0xFF8185E0u;

// __blk462 #sel_wait (the 2 player "which match" question; a9 = the choice bits, p1sel / p2sel = picked): each tick
// the cursors and highlights, SLEEPK 1, each player not yet picked: a button picks (a flash_pcurs process), the stick
// moves his choice; a11 ticks. Both picked or the time out: #both_selected (the original).
namespace qw {
constexpr uint32_t SW = 0xFF9B7BF0u, SET_CURS = 0xFF9B7D30u, R_SPP = 0xFF9B7D50u, DO_HI = 0xFF9B7DC0u,
                   R_HI = 0xFF9B7DE0u, WAKE = 0xFF9B7E30u, R_B1 = 0xFF9B7EB0u, R_GP1 = 0xFF9B7FC0u,
                   R_S1 = 0xFF9B8020u, CK_P2 = 0xFF9B8040u, R_B2 = 0xFF9B80C0u, R_GP2 = 0xFF9B81D0u,
                   R_S2 = 0xFF9B8230u, P2_DONE = 0xFF9B8250u, BOTH = 0xFF9B8410u, P1SEL = 0x011B4890u,
                   P2SEL = 0x011B48A0u, FLASH_PCURS = 0xFF9B84C0u;
}
Probe p_qw("get ready: 2 player question: a tick");
bool question_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace qw;
    switch (at) {
    case SW: break;
    case SET_CURS: goto set_curs;
    case R_SPP: goto r_spp;
    case DO_HI: goto do_hi;
    case R_HI: goto r_hi;
    case WAKE: goto wake;
    case R_B1: goto r_b1;
    case R_GP1: goto r_gp1;
    case R_S1: goto r_s1;
    case CK_P2: goto ck_p2;
    case R_B2: goto r_b2;
    case R_GP2: goto r_gp2;
    case R_S2: goto r_s2;
    case P2_DONE: goto p2_done;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(SW, 5);
        c->r[A0] = mov_ld(c, P1SEL, 0);
        c->r[A1] = mov_ld(c, P2SEL, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 1);
        c->r[A0] |= c->r[A1];
        c->z = c->r[A0] == 0;
        if (!c->z) {
            LEAF_BLK(0xFF9B7C80u, 2);
            gsp_sub(c, c->r[A0], 3, 0);
            if (c->z) goto both;
            LEAF_BLK(0xFF9B7CB0u, 2);
            c->z = !(c->r[A0] & 1);
            if (!c->z) {
                LEAF_BLK(0xFF9B7CD0u, 2);
                c->z = !(c->r[A9] & 1);
                if (c->z) goto both;
            }
            LEAF_BLK(0xFF9B7CF0u, 2);
            c->z = !((c->r[A0] >> 1) & 1);
            if (!c->z) {
                LEAF_BLK(0xFF9B7D10u, 2);
                c->z = !((c->r[A9] >> 1) & 1);
                if (c->z) goto both;
            }
        }
    set_curs:
        hit(p_qw);
        LEAF_BLK(SET_CURS, 1);
        call_original(c, 0xFF9B87E0u, R_SPP);
        return false;
    r_spp:
        LEAF_BLK(R_SPP, 3);
        c->r[A10] = mov(c, c->r[A9]);
        gsp_sub(c, c->r[A9], 3, 0);
        if (c->z) {
            LEAF_BLK(0xFF9B7DB0u, 1);                               // #coop
            c->r[A9] = 1;
        } else {
            LEAF_BLK(0xFF9B7D90u, 2);
            c->r[A9] = 0;
            c->z = 1;
        }
    do_hi:
        LEAF_BLK(DO_HI, 1);
        call_original(c, 0xFF9B4180u, R_HI);
        return false;
    r_hi:
        LEAF_BLK(R_HI, 3);
        c->r[A9] = mov(c, c->r[A10]);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, 0xFF818480u, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 2);
        c->r[A0] = mov_ld(c, P1SEL, 0);
        if (c->z) {
            LEAF_BLK(0xFF9B7E70u, 2);
            c->r[A0] = 0;
            c->z = 1;
            if (!call_leaf(c, R_B1, get_but_val_cur)) return false;
        r_b1:
            LEAF_BLK(R_B1, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {
                LEAF_BLK(0xFF9B7ED0u, 1);
                c->r[A0] = 1;
            }
            LEAF_BLK(0xFF9B7EE0u, 8);
            gsp_st(c, P1SEL, 0, c->r[A0]);
            push_l(c, c->r[A10]);
            push_l(c, c->r[A11]);
            c->r[A11] = 0;
            c->z = 1;
            c->r[A10] = mov(c, c->r[A0]);
            c->r[A1] = 0;
            c->z = 1;
            c->r[A7] = mov(c, FLASH_PCURS);
            if (!call_leaf(c, R_GP1, getprc)) return false;
        r_gp1:
            LEAF_BLK(R_GP1, 4);
            c->r[A11] = pop_l(c);
            c->r[A10] = pop_l(c);
            c->r[A0] = 0;
            c->z = 1;
            if (!call_leaf(c, R_S1, get_stick_val_cur)) return false;
        r_s1:
            LEAF_BLK(R_S1, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {                                            // #dop1_stick
                LEAF_BLK(0xFF9B8280u, 2);
                c->z = !(c->r[A0] & 1);
                if (!c->z) {
                    LEAF_BLK(0xFF9B82A0u, 2);
                    c->r[A9] &= ~1u;
                    c->z = c->r[A9] == 0;
                } else {
                    LEAF_BLK(0xFF9B82E0u, 2);
                    c->z = !((c->r[A0] >> 1) & 1);
                    if (!c->z) {
                        LEAF_BLK(0xFF9B8300u, 2);
                        c->r[A9] |= 1;
                        c->z = c->r[A9] == 0;
                    }
                }
            }
        }
    ck_p2:
        LEAF_BLK(CK_P2, 2);
        c->r[A0] = mov_ld(c, P2SEL, 0);
        if (c->z) {
            LEAF_BLK(0xFF9B8080u, 2);
            c->r[A0] = 1;                                           // movk
            if (!call_leaf(c, R_B2, get_but_val_cur)) return false;
        r_b2:
            LEAF_BLK(R_B2, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {
                LEAF_BLK(0xFF9B80E0u, 1);
                c->r[A0] = 1;
            }
            LEAF_BLK(0xFF9B80F0u, 8);
            gsp_st(c, P2SEL, 0, c->r[A0]);
            push_l(c, c->r[A10]);
            push_l(c, c->r[A11]);
            c->r[A11] = 1;                                          // movk
            c->r[A10] = mov(c, c->r[A0]);
            c->r[A1] = 0;
            c->z = 1;
            c->r[A7] = mov(c, FLASH_PCURS);
            if (!call_leaf(c, R_GP2, getprc)) return false;
        r_gp2:
            LEAF_BLK(R_GP2, 4);
            c->r[A11] = pop_l(c);
            c->r[A10] = pop_l(c);
            c->r[A0] = 1;                                           // movk
            if (!call_leaf(c, R_S2, get_stick_val_cur)) return false;
        r_s2:
            LEAF_BLK(R_S2, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {                                            // #dop2_stick: back to #sel_wait
                LEAF_BLK(0xFF9B8340u, 2);
                c->z = !(c->r[A0] & 1);
                if (!c->z) {
                    LEAF_BLK(0xFF9B8360u, 2);
                    c->r[A9] &= ~2u;
                    c->z = c->r[A9] == 0;
                    continue;
                }
                LEAF_BLK(0xFF9B83A0u, 2);
                c->z = !((c->r[A0] >> 1) & 1);
                if (c->z) continue;
                LEAF_BLK(0xFF9B83C0u, 2);
                c->r[A9] |= 2;
                c->z = c->r[A9] == 0;
                continue;
            }
        }
    p2_done:
        LEAF_BLK(P2_DONE, 1);
        if (--c->r[A11] == 0) {
            LEAF_BLK(0xFF9B8270u, 1);                               // jruc #both_selected
            break;
        }
    }
both:
    continue_original(c, BOTH);
    return false;
}
template <uint32_t A>
bool question_entry(gsp_t *c, Blocks &blk) { return question_at(c, blk, A); }

// palette_cycle (a8 = a table of palettes, 0-ended; a9 = two objects): every 4 ticks the next palette onto both;
// at the end, from the start again.
namespace pcy {
constexpr uint32_t START = 0xFF9B5470u, LOOP = 0xFF9B5490u, CALL = 0xFF9B54B0u, R_PAL = 0xFF9B54E0u,
                   WAKE = 0xFF9B5590u;
}
Probe p_pcy("palette_cycle: a step");
bool palette_cycle_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace pcy;
    switch (at) {
    case START: break;
    case LOOP: goto loop;
    case R_PAL: goto r_pal;
    case WAKE: goto wake;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(START, 2);
        c->r[A10] = mov(c, c->r[A8]);
        c->r[A11] = mov(c, c->r[A9]);
        for (;;) {
        loop:
            LEAF_BLK(LOOP, 2);
            c->r[A0] = mov_ld(c, c->r[A10], 1);
            c->r[A10] += c->fs[1];
            if (c->z) break;
            hit(p_pcy);
            LEAF_BLK(CALL, 1);
            if (!call_leaf(c, R_PAL, pal_getf_leaf)) return false;
        r_pal:
            LEAF_BLK(R_PAL, 6);
            c->r[A14] = mov_ld(c, c->r[A11], 1);
            gsp_st(c, c->r[A14] + 0x150, 0, c->r[A0]);              // OPAL
            c->r[A14] = mov_ld(c, c->r[A11] + 0x20, 1);
            gsp_st(c, c->r[A14] + 0x150, 0, c->r[A0]);
            c->r[A0] = 4;                                           // SLEEPK 4
            call_original(c, 0xFF818480u, WAKE);
            return false;
        wake:
            LEAF_BLK(WAKE, 1);                                      // jruc #pc_loop
        }
    }
}
template <uint32_t A>
bool palette_cycle_entry(gsp_t *c, Blocks &blk) { return palette_cycle_at(c, blk, A); }

}  // namespace

bool register_progress_screen(const SymbolLookup &sym, std::string &error)
{
    if (need(sym, "SUCIDE", error) != SUCIDE_A) {
        if (error.empty()) error = "unexpected SUCIDE address for PROGRESS.ASM";
        return false;
    }
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{qw::SW, leaf_entry<question_entry<qw::SW>>},
                                   {qw::SET_CURS, leaf_entry<question_entry<qw::SET_CURS>>},
                                   {qw::R_SPP, leaf_entry<question_entry<qw::R_SPP>>},
                                   {qw::DO_HI, leaf_entry<question_entry<qw::DO_HI>>},
                                   {qw::R_HI, leaf_entry<question_entry<qw::R_HI>>},
                                   {qw::WAKE, leaf_entry<question_entry<qw::WAKE>>},
                                   {qw::R_B1, leaf_entry<question_entry<qw::R_B1>>},
                                   {qw::R_GP1, leaf_entry<question_entry<qw::R_GP1>>},
                                   {qw::R_S1, leaf_entry<question_entry<qw::R_S1>>},
                                   {qw::CK_P2, leaf_entry<question_entry<qw::CK_P2>>},
                                   {qw::R_B2, leaf_entry<question_entry<qw::R_B2>>},
                                   {qw::R_GP2, leaf_entry<question_entry<qw::R_GP2>>},
                                   {qw::R_S2, leaf_entry<question_entry<qw::R_S2>>},
                                   {qw::P2_DONE, leaf_entry<question_entry<qw::P2_DONE>>},
                                   {pcy::START, leaf_entry<palette_cycle_entry<pcy::START>>},
                                   {pcy::LOOP, leaf_entry<palette_cycle_entry<pcy::LOOP>>},
                                   {pcy::R_PAL, leaf_entry<palette_cycle_entry<pcy::R_PAL>>},
                                   {pcy::WAKE, leaf_entry<palette_cycle_entry<pcy::WAKE>>}})
        if (!gsp_native_register(addr, 1, fn, "pregame screen")) {
            error = "cannot register native pregame screen entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native

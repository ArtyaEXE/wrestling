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
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{pcy::START, leaf_entry<palette_cycle_entry<pcy::START>>},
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

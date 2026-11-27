// PAL.ASM pal_getf: the color map of a foreground palette. Natively: the palette is already in color RAM (PALRAM
// holds the pointers of the NUMPAL loaded ones) -> its color map (number * 0x101). A palette not loaded yet
// (a spare slot, pal_clean, pal_set) goes on in the original.
#include "native/native.h"
#include "game/palette.h"

#include <utility>

namespace wwf::native {

namespace {

bool pal_set(gsp_t *c, Blocks &)
{
    game::queue_palette(c);
    leaf_rets(c);
    return true;
}

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP, B0, B1 };

constexpr uint32_t PAL_GETF = 0xFF815100u, LOAD_NEW = 0xFF8151B0u, PALRAM = 0x0105D420u, NUMPAL = 0x50;

Probe p_found("pal_getf: loaded (now)"), p_new("pal_getf: not loaded yet"), p_load("pal_getf: loaded into a spare slot"),
    p_full("pal_getf: no spare slot (pal_clean: the original)");

// a0 = the palette -> a0 = its color map, a1 past its PALRAM slot + 1 (as the original), Z clear. From its entry or
// a block of its search loop (gfp4 / the dsj).
constexpr uint32_t GFP4 = 0xFF815170u, GFP4_DSJ = 0xFF8151A0u;
bool pal_getf_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == GFP4_DSJ) goto dsj;
    if (at == PAL_GETF) {
        LEAF_BLK(PAL_GETF, 4);
        push_l(c, c->r[A2]);
        push_l(c, c->r[A3]);
        c->r[A1] = mov(c, PALRAM);
        c->r[A3] = mov(c, NUMPAL);
    }
    for (;;) {
        LEAF_BLK(GFP4, 3);                                          // gfp4
        c->r[A2] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        gsp_sub(c, c->r[A2], c->r[A0], 0);
        if (c->z) break;
    dsj:
        LEAF_BLK(GFP4_DSJ, 1);
        if (--c->r[A3] == 0) {                                      // dsj
            hit(p_new);
            goto load_new;
        }
    }
getpn:
    hit(p_found);
    LEAF_BLK(0xFF8153F0u, 9);                                       // getpn
    c->r[A3] = gsp_sub(c, c->r[A3], NUMPAL, 0);
    c->r[A3] = gsp_sub(c, 0, c->r[A3], 0);                          // neg
    c->r[A0] = mov(c, c->r[A3]);
    c->r[A3] = gsp_sll(c, c->r[A3], 8);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A3], 0);
    c->r[A3] = pop_l(c);
    c->r[A2] = pop_l(c);
    c->r[A1] = gsp_add(c, c->r[A1], 1, 0);
    leaf_rets(c);
    return true;
load_new:                                                           // a spare slot in PALFRAM
    LEAF_BLK(LOAD_NEW, 2);
    c->r[A1] = mov(c, PALRAM);                                      // PALFRAM
    c->r[A3] = mov(c, NUMPAL);                                      // NMFPAL
    for (;;) {
        LEAF_BLK(0xFF815200u, 2);                                   // gfp8
        c->r[A2] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        if (c->z) break;
        LEAF_BLK(0xFF815220u, 1);
        if (--c->r[A3] == 0) {                                      // none: pal_clean and again (the original)
            hit(p_full);
            continue_original(c, 0xFF815230u);
            return false;
        }
    }
    hit(p_load);
    LEAF_BLK(0xFF815310u, 8);                                       // getfp / gbp30
    push_l(c, c->r[A0]);
    push_l(c, c->r[A1]);
    c->r[A1] = mov(c, c->r[A3]);
    c->r[A1] = gsp_sub(c, c->r[A1], NUMPAL, 0);
    c->r[A1] = gsp_sub(c, 0, c->r[A1], 0);                          // neg
    c->r[A1] = gsp_sll(c, c->r[A1], 8);
    c->r[A2] = mov_ld(c, c->r[A0], 0);                              // the palette's color count
    c->r[A0] += c->fs[0];
    if (!call_leaf(c, 0xFF8153B0u, pal_set)) return false;         // callr pal_set: a free PALTRAM transfer slot
    LEAF_BLK(0xFF8153B0u, 2);
    c->r[A1] = gsp_rd(c, c->r[SP], 32);                             // mmfm sp,a0,a1
    c->r[SP] += 32;
    c->r[A0] = gsp_rd(c, c->r[SP], 32);
    c->r[SP] += 32;
    if (c->z) {                                                     // no transfer slot: #err (the original)
        continue_original(c, 0xFF8152D0u);
        return false;
    }
    LEAF_BLK(0xFF8153E0u, 1);
    c->r[A1] -= c->fs[1];
    gsp_st(c, c->r[A1], 1, c->r[A0]);
    goto getpn;
}
bool pal_getf(gsp_t *c, Blocks &blk)
{
    return pal_getf_at(c, blk, PAL_GETF);
}
template <uint32_t A>
bool pal_getf_entry(gsp_t *c, Blocks &blk)
{
    return pal_getf_at(c, blk, A);
}

}  // namespace


bool pal_getf_leaf(gsp_t *c, Blocks &blk)
{
    return pal_getf(c, blk);
}

bool register_pal(const SymbolLookup &sym, std::string &error)
{
    if (sym("PALRAM") != PALRAM || sym("getpn") != 0xFF8153F0u) {
        error = "PAL.ASM is not laid out as expected (pal_getf)";
        return false;
    }
    game::bind_palette_queue({sym, error});
    if (!error.empty()) return false;
    if (sym("gfp4") != GFP4) {
        error = "PAL.ASM is not laid out as expected (pal_clean / gfp4)";
        return false;
    }
    if (!register_leaves(sym, error, {{"pal_getf", PAL_GETF, leaf_entry<pal_getf>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {GFP4, leaf_entry<pal_getf_entry<GFP4>>},          {GFP4_DSJ, leaf_entry<pal_getf_entry<GFP4_DSJ>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "pal_getf")) {
            error = "cannot register legacy palette entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native

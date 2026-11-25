// SCREEN.ASM: the attract mode's full screen pictures. DISPLAY_ARRAY copies a picture into the bitmap, 256 rows a
// tick for 5 ticks (next_copy: COPY_ARRAY with the palette RAM switched in and out through SYSCTRL, PAL_RAM_OFF,
// SLEEP 1), then SUCIDE.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12 };

constexpr uint32_t DISPLAY_ARRAY = 0xFF9A6290u, DA_R_OFF = 0xFF9A62E0u, NEXT_COPY = 0xFF9A6300u,
                   NC_R_COPY = 0xFF9A6330u, NC_R_OFF = 0xFF9A6350u, NC_WAKE = 0xFF9A63A0u, NC_END = 0xFF9A63C0u,
                   COPY_ARRAY = 0xFF9A63F0u, COPY_NEXT = 0xFF9A6530u, PAL_RAM_OFF = 0xFF9A67B0u,
                   SYSCTRL = 0x01B00000u, SYSCOPY = 0x0105C200u, SYSCINIT = 0x987F, DMACMAP = 0x01A00080u,
                   PRCSLP_A = 0xFF818480u, SUCIDE_A = 0xFF8185E0u;

Probe p_copy("COPY_ARRAY: 256 rows"), p_nc("next_copy: a tick");

// PAL_RAM_OFF: SYSCTRL = SYSCOPY = SYSCINIT.
bool pal_ram_off(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(PAL_RAM_OFF, 4);
    c->r[A11] = mov(c, SYSCINIT);
    gsp_st(c, SYSCTRL, 0, c->r[A11]);
    gsp_st(c, SYSCOPY, 0, c->r[A11]);
    leaf_rets(c);
    return true;
}

// COPY_ARRAY (interrupts off): 256 rows from the table at a8 (+ a9) of picture a10: each word goes to the DMA color
// map with the palette RAM switched in, and to the bitmap with it switched out (two halves, 1000h apart).
bool copy_array_at(gsp_t *c, Blocks &blk, bool resume)
{
    if (resume) goto next;
    hit(p_copy);
    LEAF_BLK(COPY_ARRAY, 7);
    gsp_push(c, gsp_get_st(c));                                     // pushst
    c->st_rest &= ~GSP_ST_IE;                                       // dint
    c->r[A7] = mov(c, DMACMAP);
    c->r[A2] = mov(c, 256);
    c->r[A11] = mov(c, SYSCINIT);
    c->r[A5] = mov(c, c->r[A11]);
    c->r[A5] &= 0xF7FF;                                             // 0FFFFh-PALENB
    c->z = c->r[A5] == 0;
    do {
    next:
        LEAF_BLK(COPY_NEXT, 13);
        c->r[A3] = mov_ld(c, c->r[A8], 1);
        c->r[A8] += c->fs[1];
        c->r[A3] = gsp_add(c, c->r[A3], c->r[A9], 0);
        c->r[A0] = mov(c, c->r[A3]);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A10], 0);
        gsp_st(c, SYSCTRL, 0, c->r[A5]);
        gsp_st(c, c->r[A7], 0, gsp_ld(c, c->r[A0], 0));
        gsp_st(c, SYSCTRL, 0, c->r[A11]);
        gsp_st(c, c->r[A3], 0, gsp_ld(c, c->r[A0], 0));
        gsp_st(c, SYSCTRL, 0, c->r[A5]);
        gsp_st(c, c->r[A7], 0, gsp_ld(c, c->r[A0] + 0x1000, 0));
        gsp_st(c, SYSCTRL, 0, c->r[A11]);
        gsp_st(c, c->r[A3] + 0x1000, 0, gsp_ld(c, c->r[A0] + 0x1000, 0));
    } while (--c->r[A2] != 0);                                      // dsjs a2
    LEAF_BLK(0xFF9A66C0u, 2);
    gsp_set_st(c, gsp_pop(c));                                      // popst
    leaf_rets(c);
    return true;
}
bool copy_array(gsp_t *c, Blocks &blk) { return copy_array_at(c, blk, false); }
bool copy_next(gsp_t *c, Blocks &blk) { return copy_array_at(c, blk, true); }   // a resume inside the loop

bool display_array_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case DISPLAY_ARRAY: break;
    case DA_R_OFF: goto da_r_off;
    case NEXT_COPY: goto nc;
    case NC_R_COPY: goto r_copy;
    case NC_R_OFF: goto r_off;
    case NC_WAKE: goto wake;
    case NC_END: goto end;
    default: return false;
    }
    LEAF_BLK(DISPLAY_ARRAY, 2);
    c->r[A10] = mov(c, 0x00100000u);
    if (!call_leaf(c, DA_R_OFF, pal_ram_off)) return false;
da_r_off:
    LEAF_BLK(DA_R_OFF, 1);
    c->r[A0] = mov(c, 5);
    for (;;) {
    nc:
        hit(p_nc);
        LEAF_BLK(NEXT_COPY, 2);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A0]);
        if (!call_leaf(c, NC_R_COPY, copy_array)) return false;
    r_copy:
        LEAF_BLK(NC_R_COPY, 1);
        if (!call_leaf(c, NC_R_OFF, pal_ram_off)) return false;
    r_off:
        LEAF_BLK(NC_R_OFF, 2);
        c->r[A0] = mov(c, 1);                                       // SLEEP 1
        call_original(c, PRCSLP_A, NC_WAKE);
        return false;
    wake:
        LEAF_BLK(NC_WAKE, 2);
        c->r[A0] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        if (--c->r[A0] == 0) break;                                 // dsjs a0,next_copy
    }
end:
    LEAF_BLK(NC_END, 1);
    c->pc = SUCIDE_A;
    return false;
}
template <uint32_t A>
bool display_array_entry(gsp_t *c, Blocks &blk) { return display_array_at(c, blk, A); }


// DO_NEXT_BLOCK (a JSRP loop; a9 = the picture's next block, a10 = blocks left): every 3 ticks a DISPLAY_ARRAY
// process for array A, then one for array B (a9 moves 0A0h each time); then 25 ticks, DISPLAYON = 1, RETP.
namespace nb {
constexpr uint32_t TOP = 0xFF9A5F90u, W1 = 0xFF9A6010u, R1 = 0xFF9A6080u, W2 = 0xFF9A6120u, R2 = 0xFF9A6190u,
                   END = 0xFF9A61D0u, END_WAKE = 0xFF9A6220u;
}
Probe p_nb("DO_NEXT_BLOCK: a block");
bool next_block_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace nb;
    switch (at) {
    case TOP: break;
    case W1: goto w1;
    case R1: goto r1;
    case W2: goto w2;
    case R2: goto r2;
    case END_WAKE: goto end_wake;
    default: return false;
    }
    for (;;) {
        hit(p_nb);
        LEAF_BLK(TOP, 3);
        c->r[A8] = mov(c, 0x011643A0u);                             // ARRAYA+ARRAYS
        c->r[A0] = mov(c, 3);
        call_original(c, PRCSLP_A, W1);
        return false;
    w1:
        LEAF_BLK(W1, 3);
        c->r[A1] = 0;
        c->z = 1;
        c->r[A7] = mov(c, DISPLAY_ARRAY);
        if (!call_leaf(c, R1, getprc)) return false;
    r1:
        LEAF_BLK(R1, 4);
        c->r[A9] = gsp_add(c, c->r[A9], 0xA0, 0);
        c->r[A8] = mov(c, 0x0116E3A0u);                             // ARRAYB+ARRAYS
        c->r[A0] = mov(c, 3);
        call_original(c, PRCSLP_A, W2);
        return false;
    w2:
        LEAF_BLK(W2, 3);
        c->r[A1] = 0;
        c->z = 1;
        c->r[A7] = mov(c, DISPLAY_ARRAY);
        if (!call_leaf(c, R2, getprc)) return false;
    r2:
        LEAF_BLK(R2, 3);
        c->r[A9] = gsp_add(c, c->r[A9], 0xA0, 0);
        c->r[A10] = gsp_sub(c, c->r[A10], 1, 0);
        if (c->z) break;
    }
    LEAF_BLK(END, 2);
    c->r[A0] = mov(c, 25);
    call_original(c, PRCSLP_A, END_WAKE);
    return false;
end_wake:
    LEAF_BLK(END_WAKE, 4);
    c->r[A0] = 1;                                                   // movk
    gsp_st(c, 0x0105C140u, 0, c->r[A0]);                            // DISPLAYON
    {
        const uint32_t t = gsp_rd(c, c->r[A12], 32);                // RETP
        c->r[A12] += 32;
        c->r[A7] = DISPLAY_ARRAY;                                   // exgpc a7
        c->pc = t;
    }
    return false;
}
template <uint32_t A>
bool next_block_entry(gsp_t *c, Blocks &blk) { return next_block_at(c, blk, A); }

}  // namespace

bool register_screen_fx(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {{"DISPLAY_ARRAY", DISPLAY_ARRAY}, {"next_copy", NEXT_COPY},
                                                      {"COPY_ARRAY", COPY_ARRAY}, {"PAL_RAM_OFF", PAL_RAM_OFF}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("SCREEN.ASM is not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {DISPLAY_ARRAY, leaf_entry<display_array_entry<DISPLAY_ARRAY>>},
        {DA_R_OFF, leaf_entry<display_array_entry<DA_R_OFF>>},
        {NEXT_COPY, leaf_entry<display_array_entry<NEXT_COPY>>},
        {NC_R_COPY, leaf_entry<display_array_entry<NC_R_COPY>>},
        {NC_R_OFF, leaf_entry<display_array_entry<NC_R_OFF>>},
        {NC_WAKE, leaf_entry<display_array_entry<NC_WAKE>>},
        {NC_END, leaf_entry<display_array_entry<NC_END>>},
        {COPY_ARRAY, leaf_entry<copy_array>},
        {COPY_NEXT, leaf_entry<copy_next>},
        {nb::TOP, leaf_entry<next_block_entry<nb::TOP>>},
        {nb::W1, leaf_entry<next_block_entry<nb::W1>>},
        {nb::R1, leaf_entry<next_block_entry<nb::R1>>},
        {nb::W2, leaf_entry<next_block_entry<nb::W2>>},
        {nb::R2, leaf_entry<next_block_entry<nb::R2>>},
        {nb::END_WAKE, leaf_entry<next_block_entry<nb::END_WAKE>>},
        {PAL_RAM_OFF, leaf_entry<pal_ram_off>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "SCREEN.ASM DISPLAY_ARRAY (a block)")) {
            error = "cannot register native DISPLAY_ARRAY";
            return false;
        }
    return true;
}

}  // namespace wwf::native

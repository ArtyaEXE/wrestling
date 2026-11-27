// BAKGND.ASM scans visible modules and asks the C++ background routines to maintain their sprites.
#include "native/native.h"
#include "game/background.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t BGND_UD1 = 0xFF819F80u, UD1_AFTER_SCAN = 0xFF81A180u,
                   SCANMOD = 0xFF81A1B0u, SCAN_AFTER_ADDMOD = 0xFF81A380u, ADDMOD = 0xFF81A3E0u;
constexpr uint32_t WORLDTL = 0x01000170u, SCRNTL = 0x01000190u, SCRNLR = 0x010001B0u, BAKLST = 0x010000A0u,
                   BAKMODS = 0x010F2110u, BAKBITS = 0x010EFA00u, OFREE = 0x01000080u;
constexpr uint32_t DISP_PAD = 0x00200040u, WIDEST_BLOCK = 0xFA, BLOCK_SIZE = 0x40;
constexpr uint32_t MAP_X = 0x10, MAP_Y = 0x20, MAP_HDR = 0x30, MAP_H = 0x10;

Probe p_ud1("BGND_UD1"),
    p_scan_in("bgnd_scanmod: a module in the window"), p_scan_out("bgnd_scanmod: a module out of the window"),
    p_add_slow("bgnd_addmod: a block left of the window's left (slow check)"),
    p_add_fast("bgnd_addmod: a block (quick scan)"), p_add_on("bgnd_addmod: already on the list"),
    p_add_new("bgnd_addmod: a block in the window: add"), p_add_full("bgnd_addmod: no free object"),
    p_add_end("bgnd_addmod: right of the window: done");

// CMPXY Rs,Rd: the flags of Rd - Rs per half (X sign in V, Y sign in C).
inline void cmpxy(gsp_t *c, uint32_t rd, uint32_t rs)
{
    gsp_subxy(c, rd, rs);
}

// Scan the sorted blocks of a single module.
// a1 = block table, a2 = its end, a3 / a4 = window (module relative), a5 = headers, a7 = BAKBITS of the module,
// a9 = module position, a10 = palettes.
bool bgnd_addmod_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at != ADDMOD) return false;
    LEAF_BLK(ADDMOD, 5);
    push_regs(c, {A0, A6, A7});
    c->r[A0] = (c->r[A0] & 0xFFFF0000u) | (c->r[A3] & 0xFFFFu);     // movx a3,a0
    c->r[A0] = mov(c, gsp_sext(c->r[A0], c->fs[0]));                // sext
    c->r[A0] = gsp_sub(c, c->r[A0], WIDEST_BLOCK, 0);
    if (!game::call_cpp<game::first_background_block>(c)) return false;
    LEAF_BLK(0xFF81A460u, 1);
    if (c->z) goto x;
    LEAF_BLK(0xFF81A470u, 8);
    c->r[A6] = mov(c, BLOCK_SIZE);
    c->r[A8] = mov(c, c->r[A0]);
    c->r[A8] = gsp_sub(c, c->r[A8], c->r[A1], 0);
    c->r[A8] = gsp_srl(c, c->r[A8], 6);
    c->r[A8] = gsp_add(c, c->r[A8], c->r[A7], 0);
    c->r[A8] = gsp_sub(c, c->r[A8], 8, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A6], 0);
    c->r[A7] = mov(c, c->r[A0]);
    for (;;) {                                                      // #sclp1
        LEAF_BLK(0xFF81A500u, 4);
        c->r[A8] = gsp_add(c, c->r[A8], 1, 0);
        c->r[A7] = gsp_add(c, c->r[A7], c->r[A6], 0);
        gsp_sub(c, c->r[A7], c->r[A2], 0);
        if (is_ge(c)) goto x;
        LEAF_BLK(0xFF81A540u, 2);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A8], 8), 8));     // movb: the bakbit
        if (c->n) {
            hit(p_add_on);
            continue;
        }
        LEAF_BLK(0xFF81A560u, 3);
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_X, 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (!c->v) goto qscanstrt;                                  // x >= left: the quicker scan
        hit(p_add_slow);
        LEAF_BLK(0xFF81A5A0u, 11);
        c->r[A14] = mov_ld(c, c->r[A7] + MAP_HDR, 0);
        c->r[A14] = gsp_sll(c, c->r[A14], 20);
        c->r[A14] = gsp_srl(c, c->r[A14], 16);
        c->r[A0] = mov(c, c->r[A14]);
        c->r[A0] = gsp_sll(c, c->r[A0], 2);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A0], 0);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A5], 0);
        c->r[A0] = mov_ld(c, c->r[A14], 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (c->v) continue;                                         // x + w < left
        LEAF_BLK(0xFF81A660u, 4);
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_Y, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 16);
        cmpxy(c, c->r[A1], c->r[A4]);
        if (!c->c) continue;                                        // y >= bottom
        LEAF_BLK(0xFF81A6B0u, 5);
        c->r[A0] = mov_ld(c, c->r[A14] + MAP_H, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (c->c) continue;                                         // y + h < top
        hit(p_add_new);
        LEAF_BLK(0xFF81A710u, 1);
        if (!game::call_cpp<game::add_background_block>(c)) return false;
        if (c->c) { hit(p_add_full); goto x; }
    }
    for (;;) {                                                      // #sclp2
        LEAF_BLK(0xFF81A750u, 4);
        c->r[A8] = gsp_add(c, c->r[A8], 1, 0);
        c->r[A7] = gsp_add(c, c->r[A7], c->r[A6], 0);
        gsp_sub(c, c->r[A7], c->r[A2], 0);
        if (is_ge(c)) goto x;
        LEAF_BLK(0xFF81A790u, 2);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A8], 8), 8));
        if (c->n) {
            hit(p_add_on);
            continue;
        }
    qscanstrt:
        hit(p_add_fast);
        LEAF_BLK(0xFF81A7B0u, 4);                                   // #qscanstrt
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_Y, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 16);
        cmpxy(c, c->r[A1], c->r[A4]);
        if (!c->c) continue;
        LEAF_BLK(0xFF81A800u, 12);
        c->r[A14] = mov_ld(c, c->r[A7] + MAP_HDR, 0);
        c->r[A14] = gsp_sll(c, c->r[A14], 20);
        c->r[A14] = gsp_srl(c, c->r[A14], 16);
        c->r[A0] = mov(c, c->r[A14]);
        c->r[A0] = gsp_sll(c, c->r[A0], 2);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A0], 0);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A5], 0);
        c->r[A0] = mov_ld(c, c->r[A14] + MAP_H, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (c->c) continue;
        LEAF_BLK(0xFF81A8E0u, 3);
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_X, 0);
        cmpxy(c, c->r[A1], c->r[A4]);
        if (!c->v) {
            hit(p_add_end);
            goto x;
        }
        hit(p_add_new);
        LEAF_BLK(0xFF81A920u, 1);
        if (!game::call_cpp<game::add_background_block>(c)) return false;
        if (c->c) { hit(p_add_full); goto x; }
    }
x:
    LEAF_BLK(0xFF81A950u, 2);                                       // #x
    pop_regs(c, {A7, A6, A0});
    leaf_rets(c);
    return true;
}

// bgnd_scanmod from `at` (its entry or the return of callr bgnd_addmod). a0 = module list, a3 / a4 = window,
// a7 = BAKBITS, a8 = the first module.
bool bgnd_scanmod_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == SCAN_AFTER_ADDMOD) goto after_addmod;
    LEAF_BLK(SCANMOD, 2);
    c->r[A6] = mov(c, c->r[A7]);
    goto next;
    for (;;) {
        LEAF_BLK(0xFF81A240u, 7);                                   // #lp
        c->r[A9] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        c->r[A11] = mov_ld(c, c->r[A8], 1);
        c->r[A8] += c->fs[1];
        c->r[A11] = gsp_addxy(c, c->r[A11], c->r[A9]);
        c->r[A2] = mov_ld(c, c->r[A8], 0);
        c->r[A8] += c->fs[0];
        c->r[A6] = gsp_add(c, c->r[A6], c->r[A2], 0);
        cmpxy(c, c->r[A11], c->r[A3]);
        if (!c->v) {
            LEAF_BLK(0xFF81A2B0u, 1);
            if (!c->c) {
                LEAF_BLK(0xFF81A2C0u, 2);
                cmpxy(c, c->r[A4], c->r[A9]);
                if (!c->v) {
                    LEAF_BLK(0xFF81A2E0u, 1);
                    if (!c->c) {
                        hit(p_scan_in);
                        LEAF_BLK(0xFF81A2F0u, 8);
                        c->r[A2] = gsp_sll(c, c->r[A2], 6);
                        c->r[A1] = mov_ld(c, c->r[A8], 1);
                        c->r[A8] += c->fs[1];
                        c->r[A2] = gsp_add(c, c->r[A2], c->r[A1], 0);
                        c->r[A5] = mov_ld(c, c->r[A8], 1);
                        c->r[A8] += c->fs[1];
                        c->r[A10] = mov_ld(c, c->r[A8], 1);
                        c->r[A8] += c->fs[1];
                        c->r[A3] = gsp_subxy(c, c->r[A3], c->r[A9]);
                        c->r[A4] = gsp_subxy(c, c->r[A4], c->r[A9]);
                        gsp_push(c, SCAN_AFTER_ADDMOD);             // callr bgnd_addmod
                        if (!bgnd_addmod_at(c, blk, ADDMOD)) return false;
                    after_addmod:
                        LEAF_BLK(SCAN_AFTER_ADDMOD, 2);
                        c->r[A3] = gsp_addxy(c, c->r[A3], c->r[A9]);
                        c->r[A4] = gsp_addxy(c, c->r[A4], c->r[A9]);
                        goto next;
                    }
                }
            }
        }
        hit(p_scan_out);
    next:
        LEAF_BLK(0xFF81A3A0u, 3);                                   // #next
        c->r[A7] = mov(c, c->r[A6]);
        c->r[A8] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        if (c->z) break;
    }
    LEAF_BLK(0xFF81A3D0u, 1);                                       // #x
    leaf_rets(c);
    return true;
}

// BGND_UD1 from `at` (its entry or the return of callr bgnd_scanmod).
bool bgnd_ud1_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == UD1_AFTER_SCAN) goto after_scan;
    hit(p_ud1);
    LEAF_BLK(BGND_UD1, 12);
    push_regs(c, {A2, A3, A4, A5, A6, A7, A8, A9, A10, A11});
    c->r[A3] = mov_ld(c, WORLDTL, 1);
    c->r[A4] = mov(c, c->r[A3]);
    c->r[A0] = mov_ld(c, SCRNTL, 1);
    c->r[A3] = gsp_addxy(c, c->r[A3], c->r[A0]);
    c->r[A0] = mov_ld(c, SCRNLR, 1);
    c->r[A4] = gsp_addxy(c, c->r[A4], c->r[A0]);
    c->r[A0] = mov(c, DISP_PAD);
    c->r[A3] = gsp_subxy(c, c->r[A3], c->r[A0]);
    c->r[A4] = gsp_addxy(c, c->r[A4], c->r[A0]);
    c->r[A8] = mov(c, BAKLST);
    if (!game::call_cpp<game::discard_background_blocks>(c)) return false;
    LEAF_BLK(0xFF81A100u, 3);
    c->r[A0] = mov_ld(c, BAKMODS, 1);
    c->r[A7] = mov(c, BAKBITS);
    gsp_push(c, UD1_AFTER_SCAN);                                    // callr bgnd_scanmod
    if (!bgnd_scanmod_at(c, blk, SCANMOD)) return false;
after_scan:
    LEAF_BLK(UD1_AFTER_SCAN, 2);
    pop_regs(c, {A11, A10, A9, A8, A7, A6, A5, A4, A3, A2});
    leaf_rets(c);
    return true;
}

template <uint32_t A>
bool ud1_entry(gsp_t *c, Blocks &blk)
{
    return bgnd_ud1_at(c, blk, A);
}
template <uint32_t A>
bool scanmod_entry(gsp_t *c, Blocks &blk)
{
    return bgnd_scanmod_at(c, blk, A);
}
template <uint32_t A>
bool addmod_entry(gsp_t *c, Blocks &blk)
{
    return bgnd_addmod_at(c, blk, A);
}

}  // namespace

bool register_bakgnd(const SymbolLookup &sym, std::string &error)
{
    game::bind_background_blocks({sym, error});
    if (!error.empty()) return false;
    const std::pair<const char *, uint32_t> syms[] = {
        {"WORLDTL", WORLDTL}, {"SCRNTL", SCRNTL}, {"SCRNLR", SCRNLR}, {"BAKLST", BAKLST}, {"BAKMODS", BAKMODS},
        {"BAKBITS", BAKBITS}, {"OFREE", OFREE}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("BAKGND.ASM is not laid out as expected: ") + name;
            return false;
        }
    if (!register_leaves(sym, error, {{"BGND_UD1", BGND_UD1, leaf_entry<ud1_entry<BGND_UD1>>},
                                      {"bgnd_scanmod", SCANMOD, leaf_entry<scanmod_entry<SCANMOD>>},
                                      {"bgnd_addmod", ADDMOD, leaf_entry<addmod_entry<ADDMOD>>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {UD1_AFTER_SCAN, leaf_entry<ud1_entry<UD1_AFTER_SCAN>>},
        {SCAN_AFTER_ADDMOD, leaf_entry<scanmod_entry<SCAN_AFTER_ADDMOD>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "BAKGND (a return: continued natively)")) {
            error = "cannot register native BAKGND continuations";
            return false;
        }
    return true;
}

}  // namespace wwf::native

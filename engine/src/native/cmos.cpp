// HSTD.ASM: reading CMOS (one byte per 16-bit word at a7): RC_BYTE, RC_WORD (2 bytes, high first), RC_LONG
// (2 words); the ...I versions step a7 past what they read.
#include "native/native.h"

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8 };

constexpr uint32_t RC_BYTE = 0xFF966400u, RC_BYTEI = 0xFF966490u, RC_WORD = 0xFF9664F0u, RC_WORDI = 0xFF966610u,
                   RC_LONG = 0xFF966670u, RC_LONGI = 0xFF966790u;

bool rc_byte(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RC_BYTE, 4);
    c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A7], 8), 8));         // movb *a7,a0
    c->r[A0] = gsp_sll(c, c->r[A0], 24);
    c->r[A0] = gsp_srl(c, c->r[A0], 24);
    leaf_rets(c);
    return true;
}
bool rc_bytei(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RC_BYTEI, 1);
    if (!call_leaf(c, 0xFF9664B0u, rc_byte)) return false;
    LEAF_BLK(0xFF9664B0u, 3);
    c->r[A7] = gsp_add(c, c->r[A7], 0x10, 0);                       // C_BYTE_SIZE
    c->r[A0] = mov(c, c->r[A0]);
    leaf_rets(c);
    return true;
}
bool rc_word(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RC_WORD, 2);
    push_regs(c, {A1, A7});
    if (!call_leaf(c, 0xFF966530u, rc_bytei)) return false;
    LEAF_BLK(0xFF966530u, 4);
    c->r[A1] = mov(c, c->r[A0]);
    c->r[A1] &= 0xFF;
    c->z = c->r[A1] == 0;
    c->r[A1] = gsp_sll(c, c->r[A1], 8);
    if (!call_leaf(c, 0xFF9665A0u, rc_byte)) return false;
    LEAF_BLK(0xFF9665A0u, 4);
    c->r[A0] &= 0xFF;
    c->z = c->r[A0] == 0;
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    pop_regs(c, {A7, A1});
    leaf_rets(c);
    return true;
}
bool rc_wordi(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RC_WORDI, 1);
    if (!call_leaf(c, 0xFF966630u, rc_word)) return false;
    LEAF_BLK(0xFF966630u, 3);
    c->r[A7] = gsp_add(c, c->r[A7], 0x20, 0);                       // C_WORD_SIZE
    c->r[A0] = mov(c, c->r[A0]);
    leaf_rets(c);
    return true;
}
bool rc_long(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RC_LONG, 2);
    push_regs(c, {A1, A7});
    if (!call_leaf(c, 0xFF9666B0u, rc_wordi)) return false;
    LEAF_BLK(0xFF9666B0u, 4);
    c->r[A1] = mov(c, c->r[A0]);
    c->r[A1] &= 0xFFFF;
    c->z = c->r[A1] == 0;
    c->r[A1] = gsp_sll(c, c->r[A1], 16);
    if (!call_leaf(c, 0xFF966720u, rc_word)) return false;
    LEAF_BLK(0xFF966720u, 4);
    c->r[A0] &= 0xFFFF;
    c->z = c->r[A0] == 0;
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    pop_regs(c, {A7, A1});
    leaf_rets(c);
    return true;
}
bool rc_longi(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RC_LONGI, 1);
    if (!call_leaf(c, 0xFF9667B0u, rc_long)) return false;
    LEAF_BLK(0xFF9667B0u, 3);
    c->r[A7] = gsp_add(c, c->r[A7], 0x40, 0);                       // C_LONG_SIZE
    c->r[A0] = mov(c, c->r[A0]);
    leaf_rets(c);
    return true;
}

// ---- AUDIT.ASM / HSTD.ASM: adjustments and credits, read every tick on the select screen -------------------------
// SET_PAGE / DEF_PAGE do nothing on this board (one CMOS page); ADJ_PAGE / COIN_PAG select it (a1 kept).
constexpr uint32_t SET_PAGE = 0xFF965630u, DEF_PAGE = 0xFF90B350u, ADJ_PAGE = 0xFF90B2C0u, COIN_PAG = 0xFF909DD0u,
                   ADJPOINT = 0xFF90B020u, GET_ADJ = 0xFF90AE80u, FORM_COIN_CKSUM = 0xFF9099F0u, CCCC = 0xFF909C90u,
                   GET_CREDITS = 0xFF9062B0u, CR_STRTP = 0xFF9051F0u, CIVANIC = 0xFF8148D0u, CIVANI = 0xFF8148F0u;
constexpr uint32_t ADJUSTORG = 0x01404000u, CREDITS = 0x01402940u, COIN_CKSUM = 0x014029B0u, ADJFREPL = 0x13,
                   ADJCSTRT = 0xC;
Probe p_cccc_bad("CCCC: coin checksum bad (the original rewrites it)");

void pop_raw(gsp_t *c, int r)                                      // mmfm SP,Rn (no flags)
{
    c->r[r] = gsp_rd(c, c->r[GSP_SP], 32);
    c->r[GSP_SP] += 32;
}
bool plain_rets_at(gsp_t *c, Blocks &blk, uint32_t a)
{
    LEAF_BLK(a, 1);
    leaf_rets(c);
    return true;
}
bool set_page(gsp_t *c, Blocks &blk) { return plain_rets_at(c, blk, SET_PAGE); }
bool def_page(gsp_t *c, Blocks &blk) { return plain_rets_at(c, blk, DEF_PAGE); }
template <uint32_t ENTRY>
bool select_page(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ENTRY, 3);
    push_l(c, c->r[A1]);
    c->r[A1] = mov(c, 0);                                           // ADJUST_SELECT / COIN_SELECT
    if (!call_leaf(c, ENTRY + 0x60, set_page)) return false;
    LEAF_BLK(ENTRY + 0x60, 2);
    pop_raw(c, A1);
    leaf_rets(c);
    return true;
}
bool adj_page(gsp_t *c, Blocks &blk) { return select_page<ADJ_PAGE>(c, blk); }
bool coin_pag(gsp_t *c, Blocks &blk) { return select_page<COIN_PAG>(c, blk); }
// ADJPOINT: a0 = adjustment -> a7 = its CMOS address.
bool adjpoint(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ADJPOINT, 1);
    if (!call_leaf(c, 0xFF90B040u, adj_page)) return false;
    LEAF_BLK(0xFF90B040u, 4);
    c->r[A7] = mov(c, 0x40);                                        // ADJ_SIZE
    gsp_mpyu(c, A0, A7);
    c->r[A7] = gsp_add(c, c->r[A7], ADJUSTORG, 0);
    leaf_rets(c);
    return true;
}
// GET_ADJ: a0 = adjustment -> a0 = its value (Z from it). a1, a7 kept.
bool get_adj(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GET_ADJ, 3);
    push_l(c, c->r[A1]);
    push_l(c, c->r[A7]);
    if (!call_leaf(c, 0xFF90AEC0u, adjpoint)) return false;
    LEAF_BLK(0xFF90AEC0u, 1);
    if (!call_leaf(c, 0xFF90AEF0u, rc_long)) return false;
    LEAF_BLK(0xFF90AEF0u, 1);
    if (!call_leaf(c, 0xFF90AF10u, def_page)) return false;
    LEAF_BLK(0xFF90AF10u, 4);
    c->r[A7] = pop_l(c);
    c->r[A1] = pop_l(c);
    c->r[A0] = mov(c, c->r[A0]);
    leaf_rets(c);
    return true;
}
// FORM_COIN_CKSUM: the coin bytes' checksum against the stored one (Z: equal), a1 = the computed one.
bool form_coin_cksum(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(FORM_COIN_CKSUM, 2);
    push_regs(c, {A0, A2, A7});
    if (!call_leaf(c, 0xFF909A30u, coin_pag)) return false;
    LEAF_BLK(0xFF909A30u, 3);
    c->r[A7] = mov(c, CREDITS);                                     // COIN_CKSUM_START
    c->r[A2] = mov(c, 7);                                           // COIN_CKSUM_BYTES
    c->r[A1] = 0;
    c->z = 1;
    do {
        LEAF_BLK(0xFF909A90u, 1);                                   // CN_SUM
        if (!call_leaf(c, 0xFF909AC0u, rc_bytei)) return false;
        LEAF_BLK(0xFF909AC0u, 2);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    } while (--c->r[A2] != 0);
    LEAF_BLK(0xFF909AE0u, 5);
    c->r[A1] = ~c->r[A1];
    c->z = c->r[A1] == 0;
    c->r[A1] = gsp_sll(c, c->r[A1], 24);
    c->r[A1] = gsp_srl(c, c->r[A1], 24);
    c->r[A7] = mov(c, COIN_CKSUM);
    if (!call_leaf(c, 0xFF909B70u, rc_byte)) return false;
    LEAF_BLK(0xFF909B70u, 3);
    gsp_sub(c, c->r[A1], c->r[A0], 0);
    pop_regs(c, {A7, A2, A0});
    leaf_rets(c);
    return true;
}
// CCCC: the coin checksum good: nothing; bad: the original clears the coin bytes and stores a new one.
bool cccc(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(CCCC, 2);
    push_regs(c, {A0, A1, A2, A7});
    if (!call_leaf(c, 0xFF909CD0u, form_coin_cksum)) return false;
    LEAF_BLK(0xFF909CD0u, 1);
    if (!c->z) {
        hit(p_cccc_bad);
        continue_original(c, 0xFF909CE0u);
        return false;
    }
    LEAF_BLK(0xFF909DA0u, 2);                                       // CCCCX
    pop_regs(c, {A7, A2, A1, A0});
    leaf_rets(c);
    return true;
}
// GET_CREDITS -> a0 = credits (none: the free play adjustment). a7 kept.
bool get_credits(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GET_CREDITS, 2);
    push_l(c, c->r[A7]);
    if (!call_leaf(c, 0xFF9062E0u, coin_pag)) return false;
    LEAF_BLK(0xFF9062E0u, 2);
    c->r[A7] = mov(c, CREDITS);
    if (!call_leaf(c, 0xFF906340u, rc_byte)) return false;
    LEAF_BLK(0xFF906340u, 1);
    if (c->z) {
        LEAF_BLK(0xFF906350u, 3);
        push_l(c, c->r[A0]);
        c->r[A0] = ADJFREPL;                                        // movk
        if (!call_leaf(c, 0xFF906390u, get_adj)) return false;
        LEAF_BLK(0xFF906390u, 1);
        pop_raw(c, A0);
    }
    LEAF_BLK(0xFF9063B0u, 1);                                       // GC1
    if (!call_leaf(c, 0xFF9063D0u, def_page)) return false;
    LEAF_BLK(0xFF9063D0u, 2);
    pop_raw(c, A7);
    leaf_rets(c);
    return true;
}
// CR_STRTP: C clear if there are credits enough to start (or free play). a0, a1 kept.
bool cr_strtp(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(CR_STRTP, 4);
    push_l(c, c->r[A0]);
    push_l(c, c->r[A1]);
    c->r[A0] = ADJFREPL;                                            // movk
    if (!call_leaf(c, 0xFF905240u, get_adj)) return false;
    LEAF_BLK(0xFF905240u, 2);
    gsp_sub(c, c->r[A0], 1, 0);
    if (c->c) {
        LEAF_BLK(0xFF905270u, 1);
        if (!call_leaf(c, 0xFF905290u, cccc)) return false;
        LEAF_BLK(0xFF905290u, 1);
        if (!call_leaf(c, 0xFF9052B0u, coin_pag)) return false;
        LEAF_BLK(0xFF9052B0u, 1);
        if (!call_leaf(c, 0xFF9052D0u, get_credits)) return false;
        LEAF_BLK(0xFF9052D0u, 3);
        c->r[A1] = mov(c, c->r[A0]);
        c->r[A0] = ADJCSTRT;                                        // movk
        if (!call_leaf(c, 0xFF905310u, get_adj)) return false;
        LEAF_BLK(0xFF905310u, 1);
        gsp_sub(c, c->r[A1], c->r[A0], 0);
    }
    LEAF_BLK(0xFF905320u, 2);                                       // CR_STX
    pop_raw(c, A1);
    pop_raw(c, A0);
    leaf_rets(c);
    return true;
}

// UTIL.ASM civanic / civani: object a8 gets image a0 (offsets, size, SAG, the image's z compression bits; a1 =
// OCTRL, civanic: the object's own). Not a ROM image: ERRORLOG (the original).
bool civani_at(gsp_t *c, Blocks &blk, bool own)
{
    if (own) {
        LEAF_BLK(CIVANIC, 1);
        c->r[A1] = mov_ld(c, c->r[A8] + 0xF0, 0);                   // OCTRL
    }
    LEAF_BLK(CIVANI, 2);
    gsp_sub(c, c->r[A0], 0x07800000u, 0);                           // ROM
    if (c->c) {
        continue_original(c, 0xFF814AA0u);
        return false;
    }
    LEAF_BLK(0xFF814930u, 10);
    gsp_st(c, c->r[A8] + 0x220, 0, gsp_ld(c, c->r[A0] + 0x20, 0));
    gsp_st(c, c->r[A8] + 0x230, 0, gsp_ld(c, c->r[A0] + 0x30, 0));
    gsp_st(c, c->r[A8] + 0x170, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + 0x130, 1, gsp_ld(c, c->r[A0], 1));
    gsp_st(c, c->r[A8] + 0x110, 1, gsp_ld(c, c->r[A0] + 0x40, 1));
    c->fs[0] = 5;
    c->fe[0] = 0;
    gsp_st(c, c->r[A8] + 0xF7, 0, gsp_ld(c, c->r[A0] + 0x67, 0));
    c->fs[0] = 6;
    gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A1]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    LEAF_BLK(0xFF814A90u, 1);
    leaf_rets(c);
    return true;
}
bool civanic(gsp_t *c, Blocks &blk) { return civani_at(c, blk, true); }
bool civani(gsp_t *c, Blocks &blk) { return civani_at(c, blk, false); }

}  // namespace

bool register_cmos(const SymbolLookup &sym, std::string &error)
{
    return register_leaves(sym, error, {{"RC_BYTE", RC_BYTE, leaf_entry<rc_byte>},
                                        {"RC_BYTEI", RC_BYTEI, leaf_entry<rc_bytei>},
                                        {"RC_WORD", RC_WORD, leaf_entry<rc_word>},
                                        {"RC_WORDI", RC_WORDI, leaf_entry<rc_wordi>},
                                        {"RC_LONG", RC_LONG, leaf_entry<rc_long>},
                                        {"RC_LONGI", RC_LONGI, leaf_entry<rc_longi>},
                                        {"SET_PAGE", SET_PAGE, leaf_entry<set_page>},
                                        {"DEF_PAGE", DEF_PAGE, leaf_entry<def_page>},
                                        {"ADJ_PAGE", ADJ_PAGE, leaf_entry<adj_page>},
                                        {"COIN_PAG", COIN_PAG, leaf_entry<coin_pag>},
                                        {"ADJPOINT", ADJPOINT, leaf_entry<adjpoint>},
                                        {"GET_ADJ", GET_ADJ, leaf_entry<get_adj>},
                                        {"FORM_COIN_CKSUM", FORM_COIN_CKSUM, leaf_entry<form_coin_cksum>},
                                        {"CCCC", CCCC, leaf_entry<cccc>},
                                        {"GET_CREDITS", GET_CREDITS, leaf_entry<get_credits>},
                                        {"CR_STRTP", CR_STRTP, leaf_entry<cr_strtp>},
                                        {"civanic", CIVANIC, leaf_entry<civanic>},
                                        {"civani", CIVANI, leaf_entry<civani>}});
}

}  // namespace wwf::native

// DISPLAY.ASM: making objects.
//  - INSOBJ / INSBOBJ: an object into OBJLST / BAKLST, sorted by z, then y;
//  - GANIOF: the animation offset of image a1 with control a4 (flipped H / V);
//  - BEGINOBJ (palette from the image's ICMAP) / BEGINOBJP (palette in b0): an object from OFREE with the palette
//    (pal_getf), image, position, z, flags, velocities, then INSOBJ. Out of objects (begobjerr), a bad animation
//    offset (GANIOF #err): the original's. Native continuations at bo20 (back from a pal_getf that had to load the
//    palette) and after GANIOF.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP, B0 };

constexpr uint32_t INSBOBJ = 0xFF803430u, INSOBJ = 0xFF803470u, INS_STRT = 0xFF8034A0u, GANIOF = 0xFF805D10u,
                   GANIOF_ERR = 0xFF805EA0u, BEGOBJERR = 0xFF804A10u, PAL_GETF_A = 0xFF815100u;
constexpr uint32_t OBJLST_A = 0x01000060u, BAKLST_A = 0x010000A0u, OFREE_A = 0x01000080u, IROM = 0x02000000u;
constexpr uint32_t OXVEL = 0x20, OYVEL = 0x40, OZVEL = 0x60, OXVAL = 0x80, OYVAL = 0xA0, OYPOS = 0xB0, OZPOS = 0xD0,
                   OFLAGS = 0xE0, OCTRL = 0xF0, OSAG = 0x110, OSIZE = 0x130, OPAL = 0x150, OIMG = 0x170, OID = 0x190,
                   OPLINK = 0x1A0, ODATA_P = 0x1C0, OXANI = 0x1E0, OMISC = 0x210, ODOFF = 0x220, ODXOFF = 0x220,
                   ODYOFF = 0x230, OSCALE = 0x240, ICMAP = 0x70, IANIOFF = 0x20, IANIOFFX = 0x20, IANIOFFY = 0x30,
                   ISAG = 0x40, ICTRL = 0x60;

struct Begin {
    bool p;                                 // BEGINOBJP: the palette in b0
    uint32_t entry, bo20, body, r_ganiof;
};
constexpr Begin BEGINOBJ_ = {false, 0xFF8044F0u, 0xFF804580u, 0xFF8045C0u, 0xFF8047E0u};
constexpr Begin BEGINOBJP_ = {true, 0xFF804BC0u, 0xFF804C40u, 0xFF804C80u, 0xFF804EA0u};

Probe p_ins("INSOBJ: an object in"), p_ins_b("INSBOBJ: a background object in"), p_gan_h("GANIOF: flipped H"),
    p_gan_v("GANIOF: flipped V"), p_gan_err("GANIOF: bad offset (the original)"), p_beg("BEGINOBJ"),
    p_begp("BEGINOBJP"), p_beg_err("BEGINOBJ(P): out of objects (the original)");

// From __blk225#strt (a14 = the list head, a0 = the object).
bool ins_strt(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(INS_STRT, 3);
    push_regs(c, {A2, A3, A4});
    c->r[A1] = mov_ld(c, c->r[A0] + OZPOS, 0);
    c->r[A4] = mov_ld(c, c->r[A0] + OYPOS, 0);
    for (;;) {
        LEAF_BLK(0xFF803500u, 3);                                   // #lp
        c->r[A2] = mov(c, c->r[A14]);
        c->r[A14] = mov_ld(c, c->r[A14], 1);
        if (c->z) break;
        LEAF_BLK(0xFF803530u, 3);
        c->r[A3] = mov_ld(c, c->r[A14] + OZPOS, 0);
        gsp_sub(c, c->r[A1], c->r[A3], 0);
        if (is_gt(c)) continue;
        LEAF_BLK(0xFF803570u, 1);
        if (is_lt(c)) break;
        LEAF_BLK(0xFF803580u, 3);
        c->r[A3] = mov_ld(c, c->r[A14] + OYPOS, 0);
        gsp_sub(c, c->r[A4], c->r[A3], 0);
        if (!is_gt(c)) break;
    }
    LEAF_BLK(0xFF8035C0u, 4);                                       // #x
    gsp_st(c, c->r[A0], 1, c->r[A14]);
    gsp_st(c, c->r[A2], 1, c->r[A0]);
    pop_regs(c, {A4, A3, A2});
    leaf_rets(c);
    return true;
}
bool insobj(gsp_t *c, Blocks &blk)
{
    hit(p_ins);
    LEAF_BLK(INSOBJ, 1);
    c->r[A14] = mov(c, OBJLST_A);
    return ins_strt(c, blk);
}
bool insbobj(gsp_t *c, Blocks &blk)
{
    hit(p_ins_b);
    LEAF_BLK(INSBOBJ, 2);
    c->r[A14] = mov(c, BAKLST_A);
    return ins_strt(c, blk);
}

// a1 = image, a2 = its size (y:x), a4 = control -> a6 / a7 = the x / y animation offsets (16:16).
bool ganiof(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GANIOF, 3);
    c->r[A6] = mov_ld(c, c->r[A1] + IANIOFF, 1);
    gsp_sub(c, c->r[A6], IROM, 0);
    if (is_ge(c)) {
        hit(p_gan_err);
        continue_original(c, GANIOF_ERR);
        return false;
    }
    LEAF_BLK(0xFF805D70u, 5);                                       // #h
    c->r[A7] = 0;
    c->z = 1;
    c->r[A7] = (c->r[A7] & 0xFFFFu) | (c->r[A6] & 0xFFFF0000u);     // movy a6,a7
    c->r[A6] = gsp_sll(c, c->r[A6], 16);
    c->z = !((c->r[A4] >> 4) & 1);                                  // B_FLIPH
    if (!c->z) {
        hit(p_gan_h);
        LEAF_BLK(0xFF805DC0u, 5);
        c->r[A14] = mov(c, c->r[A2]);
        c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
        c->r[A14] = gsp_sll(c, c->r[A14], 16);
        c->r[A6] = gsp_sub(c, 0, c->r[A6], 0);
        c->r[A6] = gsp_add(c, c->r[A6], c->r[A14], 0);
    }
    LEAF_BLK(0xFF805E10u, 2);                                       // #v
    c->z = !((c->r[A4] >> 5) & 1);                                  // B_FLIPV
    if (!c->z) {
        hit(p_gan_v);
        LEAF_BLK(0xFF805E30u, 6);
        c->r[A14] = mov(c, c->r[A2]);
        c->r[A7] = gsp_sub(c, 0, c->r[A7], 0);
        c->r[A14] = gsp_srl(c, c->r[A14], 16);
        c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
        c->r[A14] = gsp_sll(c, c->r[A14], 16);
        c->r[A7] = gsp_add(c, c->r[A7], c->r[A14], 0);
    }
    LEAF_BLK(0xFF805E90u, 1);                                       // #x
    leaf_rets(c);
    return true;
}

// BEGINOBJ(P) from `at`: the entry, bo20 (after pal_getf), or after GANIOF.
// a0 / a1 = x / y (16:16), a2 = image, a3 = z, a4 = flags, a5 = id, a6 / a7 = x / y velocity -> a8 = the object.
bool beginobj_at(gsp_t *c, Blocks &blk, const Begin &b, uint32_t at)
{
    if (at == b.bo20) goto bo20;
    if (at == b.r_ganiof) goto r_ganiof;
    hit(b.p ? p_begp : p_beg);
    LEAF_BLK(b.entry, 5);
    push_regs(c, {A2, A3, A4, A6, A7, A9, A10});
    c->r[A9] = mov(c, c->r[A0]);
    c->r[A10] = mov(c, c->r[A1]);
    if (b.p)
        c->r[A0] = mov(c, c->r[B0]);
    else
        c->r[A0] = mov_ld(c, c->r[A2] + ICMAP, 1);
    if (!call_leaf(c, b.bo20, pal_getf_leaf)) return false;      // calla pal_getf
bo20:
    LEAF_BLK(b.bo20, 2);
    c->r[A8] = mov_ld(c, OFREE_A, 1);
    if (c->z) {
        hit(p_beg_err);
        continue_original(c, BEGOBJERR);
        return false;
    }
    LEAF_BLK(b.body, 18);
    c->r[A1] = mov_ld(c, c->r[A8], 1);
    gsp_st(c, OFREE_A, 1, c->r[A1]);
    gsp_st(c, c->r[A8] + OPAL, 1, c->r[A0]);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, c->r[A8] + ODATA_P, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OXANI, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OZVEL, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OMISC, 0, c->r[A0]);
    gsp_st(c, c->r[A8] + ODOFF, 1, c->r[A0]);
    c->r[A0] = mov(c, 0x01000100u);
    gsp_st(c, c->r[A8] + OSCALE, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OZPOS, 0, c->r[A3]);
    gsp_st(c, c->r[A8] + OID, 0, c->r[A5]);
    gsp_st(c, c->r[A8] + OXVEL, 1, c->r[A6]);
    gsp_st(c, c->r[A8] + OYVEL, 1, c->r[A7]);
    c->r[A1] = mov(c, c->r[A2]);
    c->r[A2] = mov_ld(c, c->r[A1], 1);
    if (!call_leaf(c, b.r_ganiof, ganiof)) return false;
r_ganiof:
    LEAF_BLK(b.r_ganiof, 17);
    gsp_st(c, c->r[A8] + ODXOFF, 0, gsp_ld(c, c->r[A1] + IANIOFFX, 0));
    gsp_st(c, c->r[A8] + ODYOFF, 0, gsp_ld(c, c->r[A1] + IANIOFFY, 0));
    c->r[A3] = mov_ld(c, c->r[A1] + ISAG, 1);
    gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A9]);
    gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A10]);
    gsp_st(c, c->r[A8] + OIMG, 1, c->r[A1]);
    gsp_st(c, c->r[A8] + OSIZE, 1, c->r[A2]);
    gsp_st(c, c->r[A8] + OSAG, 1, c->r[A3]);
    gsp_st(c, c->r[A8] + OFLAGS, 0, c->r[A4]);
    c->r[A0] = mov_ld(c, c->r[A1] + ICTRL, 0);
    c->r[A4] &= 0x803F;
    c->z = c->r[A4] == 0;
    c->r[A4] |= c->r[A0];
    c->z = c->r[A4] == 0;
    gsp_st(c, c->r[A8] + OCTRL, 1, c->r[A4]);
    pop_regs(c, {A10, A9, A7, A6, A4, A3, A2});
    gsp_st(c, c->r[A8] + OPLINK, 1, c->r[A13]);
    c->r[A0] = mov(c, c->r[A8]);
    return insobj(c, blk);                                          // jruc INSOBJ
}

template <bool P, uint32_t AT>
bool beginobj_entry(gsp_t *c, Blocks &blk)
{
    return beginobj_at(c, blk, P ? BEGINOBJP_ : BEGINOBJ_, AT);
}

}  // namespace

// BEGINOBJ from its entry (BEGINOBJW falls into it).
bool beginobj_leaf(gsp_t *c, Blocks &blk)
{
    return beginobj_at(c, blk, BEGINOBJ_, BEGINOBJ_.entry);
}
// BEGINOBJP (b0 = the palette) from its entry.
bool beginobjp_leaf(gsp_t *c, Blocks &blk)
{
    return beginobj_at(c, blk, BEGINOBJP_, BEGINOBJP_.entry);
}

bool register_objects(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"INSBOBJ", INSBOBJ}, {"INSOBJ", INSOBJ}, {"GANIOF", GANIOF}, {"begobjerr", BEGOBJERR},
        {"BEGINOBJ", BEGINOBJ_.entry}, {"BEGINOBJP", BEGINOBJP_.entry}, {"bo20", BEGINOBJ_.bo20},
        {"pal_getf", PAL_GETF_A}, {"OBJLST", OBJLST_A}, {"BAKLST", BAKLST_A}, {"OFREE", OFREE_A}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("DISPLAY.ASM (objects) is not laid out as expected: ") + name;
            return false;
        }
    if (!register_leaves(sym, error,
                         {{"INSBOBJ", INSBOBJ, leaf_entry<insbobj>},
                          {"INSOBJ", INSOBJ, leaf_entry<insobj>},
                          {"GANIOF", GANIOF, leaf_entry<ganiof>},
                          {"BEGINOBJ", BEGINOBJ_.entry, leaf_entry<beginobj_entry<false, BEGINOBJ_.entry>>},
                          {"BEGINOBJP", BEGINOBJP_.entry, leaf_entry<beginobj_entry<true, BEGINOBJP_.entry>>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {BEGINOBJ_.bo20, leaf_entry<beginobj_entry<false, BEGINOBJ_.bo20>>},
        {BEGINOBJ_.r_ganiof, leaf_entry<beginobj_entry<false, BEGINOBJ_.r_ganiof>>},
        {BEGINOBJP_.bo20, leaf_entry<beginobj_entry<true, BEGINOBJP_.bo20>>},
        {BEGINOBJP_.r_ganiof, leaf_entry<beginobj_entry<true, BEGINOBJP_.r_ganiof>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "BEGINOBJ(P) (after pal_getf / GANIOF)")) {
            error = "cannot register native BEGINOBJ continuations";
            return false;
        }
    return true;
}

}  // namespace wwf::native

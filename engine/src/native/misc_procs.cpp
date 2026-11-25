// STRING.ASM text rendering and justification.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

// STRING.ASM print_string (a4 = message_buffer) / print_string2 (a4 = the text) / print_string2b (cursor and
// justification already set): each byte of the text - 0 ends it; 1 a new line (cursor y += the line spacing, the
// justification routine mess_justify called again: __blk28 #left_justify puts x back); 32 a space (x += its width);
// else the character's image (message_ascii[ch]; none: skipped) made an object at the cursor (BEGINOBJP: DMAWNZ |
// screen relative, z 20000, message_palette, mess_objid), x += its width (unless IGNORE_CHAR_WIDTH) + the spacing.
// BEGINOBJP and other justifications are native at the dispatcher; their returns are entries. Every block is one.
namespace ps28 {
constexpr uint32_t LJ = 0xFF8F0C30u, PS = 0xFF8F0CA0u, PS2 = 0xFF8F0CD0u, PS2B = 0xFF8F0D90u, NEXT = 0xFF8F0DA0u,
                   NL = 0xFF8F0E00u, NEWLINE = 0xFF8F0E30u, R_JUST = 0xFF8F0F30u, NONL = 0xFF8F0F60u,
                   SPACE = 0xFF8F0F90u, NOSP = 0xFF8F1040u, CHAR = 0xFF8F10B0u, R_OBJ = 0xFF8F1250u,
                   WIDTH = 0xFF8F12C0u, IGN = 0xFF8F12F0u, DONE = 0xFF8F1390u, BEGINOBJP = 0xFF804BC0u;
constexpr uint32_t MESS_CURSX = 0x011628F0u, CURSX2 = 0x01162900u, CURSY = 0x01162910u, SPACE_W = 0x01162920u,
                   SPACING = 0x01162930u, LINE_SP = 0x01162940u, OBJID = 0x01162950u, JUSTIFY = 0x01162960u,
                   ASCII = 0x011623B0u, PALETTE = 0x011623D0u, IGNORE_W = 0x011629C0u, BUFFER = 0x011623F0u;
constexpr int B0 = 16;
}
Probe p_ps_char("print_string: a character object"), p_ps_space("print_string: a space"),
    p_ps_line("print_string: a new line"), p_ps_none("print_string: a character with no image");
// __blk28 #left_justify: the cursor's x back to the line's start.
bool left_justify(gsp_t *c, Blocks &blk)
{
    using namespace ps28;
    LEAF_BLK(LJ, 3);
    c->r[A0] = mov_ld(c, MESS_CURSX, 0);
    gsp_st(c, CURSX2, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}
bool print_string_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace ps28;
    switch (at) {
    case PS: break;
    case PS2: goto ps2;
    case PS2B: goto ps2b;
    case NEXT: goto next;
    case NL: goto nl;
    case NEWLINE: goto newline;
    case R_JUST: goto r_just;
    case NONL: goto nonl;
    case SPACE: goto space;
    case NOSP: goto nosp;
    case CHAR: goto chr;
    case R_OBJ: goto r_obj;
    case WIDTH: goto width;
    case IGN: goto ign;
    case DONE: goto done;
    default: return false;
    }
    LEAF_BLK(PS, 1);
    c->r[A4] = mov(c, BUFFER);
ps2:
    LEAF_BLK(PS2, 4);
    c->r[A0] = mov(c, LJ);
    gsp_st(c, JUSTIFY, 1, c->r[A0]);
    c->r[A0] = mov_ld(c, MESS_CURSX, 0);
    gsp_st(c, CURSX2, 0, c->r[A0]);
ps2b:
    LEAF_BLK(PS2B, 1);
    c->r[A4] = gsp_sub(c, c->r[A4], 8, 0);
    for (;;) {
    next:
        LEAF_BLK(NEXT, 4);                                          // #next_char
        c->r[A4] = gsp_add(c, c->r[A4], 8, 0);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A4], 8), 8));    // movb *a4,a0
        c->r[A0] &= 0xFF;
        c->z = c->r[A0] == 0;
        if (c->z) break;
    nl:
        LEAF_BLK(NL, 2);
        gsp_sub(c, c->r[A0], 1, 0);
        if (!c->z) goto nonl;
    newline:
        hit(p_ps_line);
        LEAF_BLK(NEWLINE, 7);
        c->r[A0] = mov_ld(c, LINE_SP, 0);
        c->r[A1] = mov_ld(c, CURSY, 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        gsp_st(c, CURSY, 0, c->r[A1]);
        c->r[A0] = mov_ld(c, JUSTIFY, 1);
        c->r[A4] = gsp_add(c, c->r[A4], 8, 0);
        if (c->r[A0] == LJ) {                                       // call a0: the justification
            if (!call_leaf(c, R_JUST, left_justify)) return false;
        } else {
            call_original(c, c->r[A0], R_JUST);
            return false;
        }
    r_just:
        LEAF_BLK(R_JUST, 2);
        c->r[A4] = gsp_sub(c, c->r[A4], 8, 0);
        continue;
    nonl:
        LEAF_BLK(NONL, 2);                                          // #no_newline
        gsp_sub(c, c->r[A0], 32, 0);
        if (!c->z) goto nosp;
    space:
        hit(p_ps_space);
        LEAF_BLK(SPACE, 5);
        c->r[A0] = mov_ld(c, SPACE_W, 0);
        c->r[A1] = mov_ld(c, CURSX2, 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        gsp_st(c, CURSX2, 0, c->r[A1]);
        continue;
    nosp:
        LEAF_BLK(NOSP, 5);                                          // #no_space
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A1] = mov_ld(c, ASCII, 1);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);
        c->r[A2] = mov_ld(c, c->r[A0], 1);
        if (c->z) {
            hit(p_ps_none);
            continue;
        }
    chr:
        hit(p_ps_char);
        LEAF_BLK(CHAR, 13);
        for (int r : {A4, A8}) {                                    // move a4 / a8,-*sp,1
            c->r[GSP_SP] -= c->fs[1];
            gsp_st(c, c->r[GSP_SP], 1, c->r[r]);
        }
        c->r[B0] = mov_ld(c, PALETTE, 1);
        c->r[A0] = mov_ld(c, CURSX2, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        c->r[A1] = mov_ld(c, CURSY, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 16);
        c->r[A3] = mov(c, 20000);
        c->r[A4] = mov(c, 0xA002);                                  // DMAWNZ | M_SCRNREL
        c->r[A5] = mov_ld(c, OBJID, 0);
        c->r[A6] = 0;                                               // clr
        c->z = 1;
        c->r[A7] = 0;
        c->z = 1;
        call_original(c, BEGINOBJP, R_OBJ);
        return false;
    r_obj:
        LEAF_BLK(R_OBJ, 3);
        c->r[A1] = mov_ld(c, CURSX2, 0);
        c->r[A0] = mov_ld(c, IGNORE_W, 0);
        if (!c->z) goto ign;
    width:
        LEAF_BLK(WIDTH, 2);
        c->r[A0] = mov_ld(c, c->r[A8] + 0x130, 0);                  // OSIZEX
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    ign:
        LEAF_BLK(IGN, 6);                                           // #IGNORE_IT
        c->r[A0] = mov_ld(c, SPACING, 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        gsp_st(c, CURSX2, 0, c->r[A1]);
        for (int r : {A8, A4}) {                                    // move *sp+,a8 / a4,1
            const uint32_t v = gsp_ld(c, c->r[GSP_SP], 1);
            c->r[GSP_SP] += c->fs[1];
            c->r[r] = mov(c, v);
        }
    }
done:
    LEAF_BLK(DONE, 1);
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool print_string_entry(gsp_t *c, Blocks &blk) { return print_string_at(c, blk, A); }

}  // namespace

bool register_misc_procs(const SymbolLookup &sym, std::string &error)
{
    if (sym("print_string") != ps28::PS || sym("print_string2") != ps28::PS2 || sym("print_string2b") != ps28::PS2B ||
        sym("__blk28#next_char") != ps28::NEXT || sym("__blk28#no_space") != ps28::NOSP ||
        sym("__blk28#IGNORE_IT") != ps28::IGN || sym("__blk28#done") != ps28::DONE ||
        sym("__blk28#left_justify") != ps28::LJ || sym("BEGINOBJP") != ps28::BEGINOBJP ||
        sym("message_buffer") != ps28::BUFFER || sym("mess_justify") != ps28::JUSTIFY) {
        error = "STRING.ASM's print_string is not laid out as expected";
        return false;
    }
    {
        using namespace ps28;
        const std::pair<uint32_t, gsp_native_fn> ps_entries[] = {
            {LJ, leaf_entry<left_justify>},
            {PS, leaf_entry<print_string_entry<PS>>},           {PS2, leaf_entry<print_string_entry<PS2>>},
            {PS2B, leaf_entry<print_string_entry<PS2B>>},       {NEXT, leaf_entry<print_string_entry<NEXT>>},
            {NL, leaf_entry<print_string_entry<NL>>},           {NEWLINE, leaf_entry<print_string_entry<NEWLINE>>},
            {R_JUST, leaf_entry<print_string_entry<R_JUST>>},   {NONL, leaf_entry<print_string_entry<NONL>>},
            {SPACE, leaf_entry<print_string_entry<SPACE>>},     {NOSP, leaf_entry<print_string_entry<NOSP>>},
            {CHAR, leaf_entry<print_string_entry<CHAR>>},       {R_OBJ, leaf_entry<print_string_entry<R_OBJ>>},
            {WIDTH, leaf_entry<print_string_entry<WIDTH>>},     {IGN, leaf_entry<print_string_entry<IGN>>},
            {DONE, leaf_entry<print_string_entry<DONE>>},
        };
        for (const auto &[addr, fn] : ps_entries)
            if (!gsp_native_register(addr, 1, fn, "print_string (STRING.ASM __blk28)")) {
                error = "cannot register native print_string";
                return false;
            }
    }
    return true;
}

}  // namespace wwf::native

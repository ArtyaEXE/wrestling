// BAKGND.ASM keeps the visible part of each sorted map on the background object list.
#include "game/background.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace B = eq::bakgnd_asm;
namespace D = eq::display;
uint32_t free_objects;
native::Probe binary("bgnd_get1stx: a binary search step"), absent("bgnd_get1stx: none"),
    found("bgnd_get1stx: found"), removed("bgnd_delnonvis: offscreen"), retained("bgnd_delnonvis: visible");

bool visible_block(gsp_t *c, uint32_t object)
{
    auto &r = c->r;
    r[A7] = rd_word(c,object+D::OXPOS);
    gsp_subxy(c,r[A4],r[A7]);
    if (c->v) return false;
    r[A0] = rd_word(c,object+D::OYPOS) << 16;
    gsp_subxy(c,r[A4],r[A0]);
    if (c->c) return false;
    r[A1] = gsp_ld(c,object+D::OIMG,1);
    r[A6] = rd_word(c,r[A1]+B::MAP_W);
    r[A7] += r[A6];
    gsp_subxy(c,r[A7],r[A3]);
    if (c->v) return false;
    r[A7] = rd_word(c,r[A1]+B::MAP_H) << 16;
    r[A0] += r[A7];
    gsp_subxy(c,r[A0],r[A3]);
    return !c->c;
}
}

bool first_background_block(gsp_t *c)
{
    auto &r = c->r;
    const auto xs = r[A1]+B::MAP_X;
    uint32_t low = 0, high = (r[A2]-r[A1])/B::BLOCK_SIZE;
    r[A14] = 5;
    while (high-low > r[A14]) {
        native::hit(binary);
        const auto mid = low + (high-low)/2;
        const auto x = rd_word(c,xs+mid*B::BLOCK_SIZE);
        gsp_sub(c,x,r[A0],0);
        if (c->n ^ c->v) low = mid;
        else high = mid;
    }
    const auto end = xs+high*B::BLOCK_SIZE;
    auto position = xs+low*B::BLOCK_SIZE;
    do {
        gsp_sub(c,rd_word(c,position),r[A0],0);
        if (!(c->n ^ c->v)) {
            native::hit(found);
            r[A0] = gsp_sub(c,position,B::MAP_X,0);
            return true;
        }
        position += B::BLOCK_SIZE;
        gsp_sub(c,position,end,0);
    } while ((c->n ^ c->v) || c->z);
    native::hit(absent);
    r[A0] = 0; c->z = 1;
    return true;
}

bool discard_background_blocks(gsp_t *c)
{
    auto &r = c->r;
    auto link = r[A8];
    for (;;) {
        r[A9] = link;
        r[A8] = gsp_ld(c,link,1);
        set_result_flags(c,r[A8]);
        if (!r[A8]) return true;
        if (visible_block(c,r[A8])) {
            native::hit(retained);
            link = r[A8];
        } else {
            native::hit(removed);
            r[A0] = gsp_ld(c,r[A8]+D::OPLINK,1);
            r[A7] = gsp_rd(c,r[A0],8) & 0x7f;
            gsp_wr(c,r[A0],8,r[A7]); c->c = 0;
            gsp_st(c,link,1,gsp_ld(c,r[A8],1));
            r[A0] = gsp_ld(c,free_objects,1);
            gsp_st(c,r[A8],1,r[A0]);
            gsp_st(c,free_objects,1,r[A8]);
        }
    }
}

void bind_background_blocks(const Symbols &s) { free_objects = s("OFREE"); }

bool register_background_blocks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_background_blocks(s);
    const auto first = s("bgnd_get1stx"), discard = s("bgnd_delnonvis");
    if (!error.empty()) return false;
    if (!gsp_native_register(first,1,[](gsp_t *c){ first_background_block(c); return returns(c); },"bgnd_get1stx") ||
        !gsp_native_register(discard,1,[](gsp_t *c){ discard_background_blocks(c); return returns(c); },"bgnd_delnonvis")) {
        error = "cannot register background block lookup";
        return false;
    }
    return true;
}
}

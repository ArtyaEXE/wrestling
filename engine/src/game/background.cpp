// BAKGND.ASM keeps the visible part of each sorted map on the background object list.
#include "game/background.h"
#include "game/crowd_tracks.h"
#include "game/objects.h"
#include "game/palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace B = eq::bakgnd_asm;
namespace D = eq::display;
uint32_t free_objects, after_get, callbacks, after_callback, depths;
native::Probe binary("bgnd_get1stx: a binary search step"), absent("bgnd_get1stx: none"),
    found("bgnd_get1stx: found"), removed("bgnd_delnonvis: offscreen"), retained("bgnd_delnonvis: visible");

native::Probe new_block("bgnd_addblk: allocated"), no_slot("bgnd_addblk: no object"), ordinary("bgnd_addblk: background list"),
    animated("bgnd_addblk: depth callback"), foreground("bgnd_addblk: fixed foreground depth");

bool visible_block(gsp_t *c, uint32_t object)
{
    auto &r = c->r;
    r[A7] = rd_word(c,object+D::OXPOS);
    gsp_subxy(c,r[A4],r[A7]);
    if ((((r[A4] & 0xFFFFu) - (r[A7] & 0xFFFFu)) & 0x8000u) != 0) return false;
    r[A0] = rd_word(c,object+D::OYPOS) << 16;
    gsp_subxy(c,r[A4],r[A0]);
    if ((((r[A4] >> 16) - (r[A0] >> 16)) & 0x8000u) != 0) return false;
    r[A1] = load_field(c,object+D::OIMG,1);
    r[A6] = rd_word(c,r[A1]+B::MAP_W);
    r[A7] += r[A6];
    gsp_subxy(c,r[A7],r[A3]);
    if ((((r[A7] & 0xFFFFu) - (r[A3] & 0xFFFFu)) & 0x8000u) != 0) return false;
    r[A7] = rd_word(c,r[A1]+B::MAP_H) << 16;
    r[A0] += r[A7];
    gsp_subxy(c,r[A0],r[A3]);
    return (((r[A0] >> 16) - (r[A3] >> 16)) & 0x8000u) == 0;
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
        if (static_cast<int32_t>(x) < static_cast<int32_t>(r[A0])) low = mid;
        else high = mid;
    }
    const auto end = xs+high*B::BLOCK_SIZE;
    auto position = xs+low*B::BLOCK_SIZE;
    do {
        const auto value = rd_word(c,position);
        gsp_sub(c,value,r[A0],0);
        if (static_cast<int32_t>(value) >= static_cast<int32_t>(r[A0])) {
            native::hit(found);
            r[A0] = gsp_sub(c,position,B::MAP_X,0);
            return true;
        }
        position += B::BLOCK_SIZE;
        gsp_sub(c,position,end,0);
    } while (static_cast<int32_t>(position) <= static_cast<int32_t>(end));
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
        r[A8] = next_object_slot(c, link, c->fs[1]);
        set_result_flags(c,r[A8]);
        if (!r[A8]) return true;
        if (visible_block(c,r[A8])) {
            native::hit(retained);
            link = r[A8];
        } else {
            native::hit(removed);
            r[A0] = load_field(c,r[A8]+D::OPLINK,1);
            r[A7] = read_raw(c,r[A0],8) & 0x7f;
            write_raw(c,r[A0],8,r[A7]); c->c = 0;
            set_object_link(c, link, next_object_slot(c, r[A8], c->fs[1]), c->fs[1]);
            r[A0] = next_object_slot(c, free_objects, c->fs[1]);
            set_object_link(c, r[A8], r[A0], c->fs[1]);
            set_object_link(c, free_objects, r[A8], c->fs[1]);
        }
    }
}

bool add_background_block_full(gsp_t *c, bool *full)
{
    *full = false;
    auto &r = c->r;
    for (int reg : {A0,A2,A3,A4}) push_word(c,r[reg]);
    push_word(c,after_get);
    if (!allocate_sprite_slot(c)) return false;
    pop_word(c);
    const auto object = r[A0];
    if (!object) { native::hit(no_slot); *full = true; c->c = 1; }
    else {
        native::hit(new_block);
        const auto block = r[A7];
        write_raw(c,r[A8],8,read_raw(c,r[A8],8) | 0x80);
        store_field(c,object+D::OPLINK,1,r[A8]);
        for (auto field : {D::OID,D::OFLAGS}) store_field(c,object+field,0,0);
        for (auto field : {D::OXVEL,D::OYVEL}) store_field(c,object+field,1,0);
        store_field(c,object+D::OSCALE,1,0x01000100u);
        const auto position = gsp_addxy(c,load_field(c,block+B::MAP_X,1),r[A9]);
        store_field(c,object+D::OXPOS,0,position);
        store_field(c,object+D::OYPOS,0,position>>16);
        r[A3] = rd_word(c,block);
        const auto depth = gsp_zext(r[A3],c->fs[0])>>8;
        store_field(c,object+D::OZPOS,0,depth);
        const auto header = rd_word(c,block+B::MAP_HDR);
        const auto image = r[A5] + (header & 0xfff) * 80;
        r[A14] = ((header>>12)&15)<<9;
        const auto palette = gsp_add(c,r[A14]+(r[A3]&15)*32,r[A10],0);
        r[A2] = object;
        r[A0] = load_field(c,palette,1);
        r[A4] = image; set_result_flags(c,image);
        const auto color = load_palette_color(c, r[A0]);
        store_field(c,object+D::OPAL,1,gsp_zext(color,c->fs[0]));
        r[A0] = object;
        store_field(c,object+D::OIMG,1,image);
        auto control = rd_word(c,image+B::MAP_CTRL) | 0x8002u;
        if (!(r[A3]&0x40)) ++control;
        control |= r[A3]&0x30;
        r[A4] = gsp_zext(control,c->fs[0]);
        r[A2] = load_field(c,image,1);
        r[A3] = load_field(c,image+c->fs[1],1);
        wr_long(c,object+D::OSIZE,r[A2]);
        wr_long(c,object+D::OSAG,r[A3]);
        wr_long(c,object+D::OCTRL,r[A4]);
        r[A1] = object+D::OCTRL;
        r[A4] = rd_word(c,object+D::OZPOS);
        gsp_sub(c,r[A4],80,0);
        if (static_cast<int32_t>(r[A4]) < 80) {
            native::hit(ordinary);
            Frame call(c); insert_object(c,ObjectList::background);
        } else {
            gsp_sub(c,r[A4],100,0);
            if (static_cast<int32_t>(r[A4]) < 100) {
                native::hit(animated);
                r[A14] = load_field(c,gsp_add(c,(r[A4]-80)*32,callbacks,0),1);
                set_result_flags(c,r[A14]);
                push_word(c,after_callback);
                if (!attach_background_actor(c,r[A14])) return false;
                pop_word(c);
            } else {
                native::hit(foreground);
                r[A4] = rd_word(c,gsp_add(c,(r[A4]-100)*16,depths,0));
                store_field(c,object+D::OZPOS,0,r[A4]);
            }
            r[A4] = rd_word(c,object+D::OFLAGS) | D::M_BOBJ;
            store_field(c,object+D::OFLAGS,0,r[A4]);
            r[A4] = 0; c->z = 1;
            store_field(c,object+D::OXVEL,1,0); store_field(c,object+D::OYVEL,1,0);
            Frame call(c); insert_object(c,ObjectList::foreground);
        }
        c->c = 0;
    }
    for (int reg : {A4,A3,A2,A0}) r[reg] = pop_word(c);
    return true;
}

bool add_background_block(gsp_t *c)
{
    bool full;
    return add_background_block_full(c, &full);
}

void bind_background_blocks(const Symbols &s)
{
    bind_object_lists(s); bind_background_actors(s);
    free_objects = s("OFREE");
    after_get = s("BAKGND::bgnd_addblk.after_getobj");
    callbacks = s("z_t");
    after_callback = s("BAKGND::__blk26#trans.after_a14");
    depths = s("__blk26#ztbl");
}

bool register_background_blocks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_background_blocks(s);
    const auto first = s("bgnd_get1stx"), discard = s("bgnd_delnonvis"), add = s("bgnd_addblk");
    if (!error.empty()) return false;
    if (!register_native(add,1,[](gsp_t *c){return add_background_block(c) ? returns(c) : 1;},"bgnd_addblk") ||
        !register_native(first,1,[](gsp_t *c){ first_background_block(c); return returns(c); },"bgnd_get1stx") ||
        !register_native(discard,1,[](gsp_t *c){ discard_background_blocks(c); return returns(c); },"bgnd_delnonvis")) {
        error = "cannot register background block lookup";
        return false;
    }
    return true;
}
}

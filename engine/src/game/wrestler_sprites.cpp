// ANIM.ASM lays the wrestler, his shadow, and the object he holds on the DMA display list.
#include "game/fighter_motion.h"
#include "game/wrestler_sprites.h"
#include "game/lockup.h"
#include "game/palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P=eq::plyr;
namespace D=eq::display;
namespace I=eq::sys;
namespace A=eq::anim;
struct { uint32_t roster,shadow,tick,after_trap; } arena;
LockupHandlers attachment_lockup;
constexpr uint32_t offscreen=uint32_t(-100)<<16;
native::Probe far_side("set_images: outside the ring, far side"), no_shadow("set_images: no shadow"),
    invisible("set_images: invisible"), secondary("set_images: second image"), attachment("set_images: attached image"),
    new_attachment("set_images: new attached image"), flipped("set_images: attached image flipped"),
    failed_palette("set_images: missing attachment palette"), extra_piece("set_images: further body piece");

void plot_piece(gsp_t *c)
{
    auto &r=c->r;
    const auto img=r[A0], wrestler=r[A13];
    const auto obj=r[A8]=load_field(c,r[A3],1);
    r[A3]+=c->fs[1];
    store_field(c,obj+D::OXVAL,1,r[A5]); store_field(c,obj+D::OYVAL,1,r[A6]);
    store_field(c,obj+D::OZVAL,1,load_field(c,wrestler+P::OBJ_PRIORITY,1));
    store_field(c,obj+D::OIMG,1,img); store_field(c,obj+D::OSIZE,1,load_field(c,img,1));
    store_field(c,obj+D::OSAG,1,load_field(c,img+I::ISAG,1));
    store_field(c,obj+D::ODXOFF,0,rd_word(c,img+I::IANIOFFX)+r[A10]);
    r[A1]=gsp_add(c,rd_word(c,img+I::IANIOFFY),r[A11],0);
    store_field(c,obj+D::ODYOFF,0,r[A1]);
    write_raw(c,obj+D::OCTRL+7,8,read_raw(c,img+I::ICTRL+7,8));
    write_raw(c,obj+D::OCTRL,6,r[A7]);
    c->fs[0]=16; c->fe[0]=1;
    store_field(c,obj+D::OCONST,0,rd_word(c,wrestler+P::OBJ_CONST));
}

void body_frame(gsp_t *c)
{
    auto &r=c->r;
    plot_piece(c);
    r[A1]=rd_word(c,r[A13]+P::OBJ_PAL);
    store_field(c,r[A8]+D::OPAL,0,r[A1]);
    r[A4]=rd_word(c,r[A0]+I::IPCOUNT);
    r[A0]+=I::IANI2Y;
    while ((r[A4]=gsp_sub(c,r[A4],1,0))!=0) {
        native::hit(extra_piece);
        r[A0]+=I::ICBZ-I::IANI2Y;
        plot_piece(c);
        r[A1]=rd_word(c,r[A13]+P::OBJ_PAL);
        store_field(c,r[A8]+D::OPAL,0,r[A1]);
    }
}

bool place_attachment(gsp_t *c)
{
    auto &r=c->r;
    const auto w=r[A13], obj=r[A8]=load_field(c,w+P::ATTIMG_IMG,1);
    const auto img=r[A0]=load_field(c,w+P::ATTIMG_CUR_FRAME,1);
    set_result_flags(c,img);
    if (!img) {
        store_field(c,obj+D::OXVAL,1,0);
        r[A0]=offscreen; set_result_flags(c,r[A0]);
        store_field(c,obj+D::OYVAL,1,r[A0]);
        return true;
    }
    native::hit(attachment);
    r[A1]=load_field(c,w+P::ATTIMG_LAST_FRAME,1);
    if (gsp_sub(c,r[A1],img,0)) {
        native::hit(new_attachment);
        store_field(c,obj+D::OIMG,1,img); store_field(c,obj+D::OSIZE,1,load_field(c,img,1));
        store_field(c,obj+D::OSAG,1,load_field(c,img+I::ISAG,1));
        r[A0]=load_field(c,img+I::ICMAP,1); set_result_flags(c,r[A0]);
        const auto slot = load_game_palette(c, r[A0]);
        if (!slot) {
            native::hit(failed_palette);
            if (!try_complete_lockup(c, attachment_lockup, arena.after_trap) &&
                !run_legacy_lockup(c, arena.after_trap)) return false;
        }
        store_field(c,obj+D::OPAL,0,slot ? slot->color_map() : r[A0]);
        r[A0]=load_field(c,obj+D::OIMG,1);
        write_raw(c,obj+D::OCTRL+7,8,read_raw(c,r[A0]+I::ICTRL+7,8));
        r[A7]=rd_word(c,w+P::OBJ_CONTROL)&63;
        write_raw(c,obj+D::OCTRL,6,r[A7]); c->fs[0]=16; c->fe[0]=1;
        store_field(c,obj+D::OCONST,0,rd_word(c,w+P::OBJ_CONST));
        store_field(c,w+P::ATTIMG_LAST_FRAME,1,load_field(c,w+P::ATTIMG_CUR_FRAME,1));
    }
    const auto x=fighter_grapple_offset(c, w, GrappleOffset::image_x);
    r[A14]=rd_word(c,w+P::OBJ_CONTROL);
    r[A1]=r[A14]&D::M_FLIPH;
    if (r[A1]) native::hit(flipped);
    store_field(c,obj+D::OXVAL,1,r[A5]+((r[A1] ? 0u-x : x)<<16));
    store_field(c,obj+D::OFLAGS,0,(rd_word(c,obj+D::OFLAGS)&~D::M_FLIPH)|r[A1]);
    store_field(c,obj+D::OYVAL,1,r[A6]-(fighter_grapple_offset(c, w, GrappleOffset::image_y)<<16));
    store_field(c,obj+D::OZVAL,1,load_field(c,w+P::OBJ_PRIORITY,1)+(fighter_grapple_offset(c, w, GrappleOffset::image_z)<<16));
    r[A11]=rd_word(c,w+P::OBJ_YPOSINT); r[A0]=load_field(c,obj+D::OIMG,1);
    r[A1]=gsp_add(c,rd_word(c,r[A0]+I::IANIOFFY),r[A11],0);
    store_field(c,obj+D::ODYOFF,0,r[A1]); store_field(c,obj+D::ODXOFF,0,rd_word(c,r[A0]+I::IANIOFFX));
    return true;
}

bool layout_one(gsp_t *c)
{
    auto &r=c->r;
    const auto w=r[A13];
    auto priority=load_field(c,w+P::OBJ_ZPOS,1)|0x10000000u;
    if (fighter_word(c, w, FighterWord::ring_level) && int32_t(priority)<=0x15ac0000) {
        native::hit(far_side); priority-=0x01e50000u;
    }
    store_field(c,w+P::OBJ_PRIORITY,1,priority);
    r[A5]=load_field(c,w+P::OBJ_XPOS,1);
    r[A6]=rd_word(c,w+P::OBJ_ZPOSINT)*eq::ring::Y_SCALE_MULTIPLIER;
    r[A3]=load_field(c,w+P::OBJ_BASE,1);
    r[A2]=load_field(c,w+P::OBJ_PRIORITY,1);
    for (unsigned i=0;i<eq::game::MAX_PIECES;++i) {
        const auto obj=load_field(c,r[A3]+i*c->fs[1],1);
        store_field(c,obj+D::OSAG,1,0); store_field(c,obj+D::OXVAL,1,offscreen);
        store_field(c,obj+D::OYVAL,1,r[A6]); store_field(c,obj+D::OZVAL,1,r[A2]);
    }
    r[A7]=(rd_word(c,w+P::OBJ_CONTROL)&0x30u)|I::DMAWNZ;
    r[A10]=0; r[A11]=fighter_word(c, w, FighterWord::ground_height);
    store_field(c,w+P::PLYR_SHADOW,0,0); r[A0]=arena.shadow;
    save_register(c,load_field(c,w+P::OBJ_PRIORITY,1));
    store_field(c,w+P::OBJ_PRIORITY,1,fighter_word(c, w, FighterWord::ring_level) ? 0x106a0000u : 0x13c80000u);
    plot_piece(c);
    r[A14]=restore_register(c); store_field(c,w+P::OBJ_PRIORITY,1,r[A14]);
    r[A0]=rd_word(c,r[A8]+D::OXPOS);
    if (fighter_track(c, w, FighterTrack::main).read(TrackWord::mode)&(1u<<A::MODE_NOSHADOW_BIT)) { native::hit(no_shadow); r[A0]=0; }
    r[A1]=rd_word(c,r[A8]+D::OYPOS)&1u;
    r[A0]=(r[A0]&~1u)|((rd_word(c,arena.tick)&1u)^r[A1]);
    store_field(c,r[A8]+D::OXPOS,0,r[A0]);
    r[A14]=fighter_track(c, w, FighterTrack::main).read(TrackWord::mode);
    if (r[A14]&(1u<<A::MODE_INVISIBLE_BIT)) native::hit(invisible);
    else {
        r[A7]=rd_word(c,w+P::OBJ_CONTROL)&63;
        r[A10]=0; r[A11]=rd_word(c,w+P::OBJ_YPOSINT); r[A0]=fighter_track(c, w, FighterTrack::main).load(TrackLong::frame);
        body_frame(c);
        r[A9]=fighter_track(c, w, FighterTrack::main).load(TrackLong::frame);
        r[A14]=gsp_add(c,load_field(c,r[A9]+I::IANI2X,1),1,0);
        if (!r[A14]) {
            r[A0]=A::MODE_END; set_result_flags(c,r[A0]);
            store_field(c,w+P::ANIMODE2,0,r[A0]);
        } else {
            native::hit(secondary);
            r[A10]=rd_word(c,r[A9]+I::IANIOFFX)-rd_word(c,r[A9]+I::IANI2X);
            r[A14]=rd_word(c,r[A9]+I::IANI2Y);
            r[A11]+=rd_word(c,r[A9]+I::IANIOFFY)-r[A14];
            r[A0]=fighter_track(c, w, FighterTrack::secondary).load(TrackLong::frame);
            body_frame(c);
        }
    }
    return place_attachment(c);
}
}

bool layout_wrestler_sprites(gsp_t *c)
{
    auto &r=c->r;
    save_register(c,r[A13]);
    r[A1]=arena.roster; r[A2]=eq::game::NUM_WRES;
    do {
        r[A13]=load_wrestler_at_slot(c, r[A1]); r[A1]+=c->fs[1];
        set_result_flags(c,r[A13]);
        if (r[A13]) {
            push_word(c,r[A1]); push_word(c,r[A2]);
            if (!call_cpp<layout_one>(c)) return false;
            r[A2]=pop_word(c); r[A1]=pop_word(c);
        }
    } while (--r[A2]);
    r[A13]=restore_register(c);
    return true;
}

void bind_wrestler_sprites(const Symbols &s)
{
    bind_palette_allocation(s);
    attachment_lockup = bind_lockup(s);
    arena={s("process_ptrs"),s("shadow"),s("PCNT"),s("__blk535#AOK")};
}

bool register_wrestler_sprites(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_wrestler_sprites(s);
    const auto entry=s("set_images");
    if (!error.empty()) return false;
    if (!register_native(entry,1,[](gsp_t *c){return layout_wrestler_sprites(c) ? returns(c) : 1;},"set_images")) {
        error="cannot register wrestler sprite layout";
        return false;
    }
    return true;
}
}

// ROPES.ASM: each rope has a script of repeated sequences. A frame updates its two sprites.
#include "game/ropes.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace R = eq::ropes_asm;
namespace I = eq::sys;
struct { uint32_t image,error,after_top,after_bottom; } rope;
native::Probe bad("fastanic: bad image"), image_ok("fastanic: applied"),
    idle("rope_update: no script / no object"), hold("rope_update: holds the frame"),
    frame("rope_update: next frame"), redirect("rope_update: sequence goto"), repeat("rope_update: sequence repeated"),
    advance("rope_update: next sequence"), script_jump("rope_update: script goto"), end("rope_update: end of script"),
    single("rope_update: front/back rope (one image)"), pair("rope_update: side rope (two images)");

bool set_rope_image(gsp_t *c)
{
    const auto obj=c->r[A8], img=c->r[A0];
    gsp_sub(c,img,I::ROM,0);
    if (c->c) {
        native::hit(bad);
        return report_error(c,rope.error,2,2);
    }
    native::hit(image_ok);
    gsp_st(c,obj+D::ODOFF,1,gsp_ld(c,img+I::IANIOFF,1));
    gsp_st(c,obj+D::OIMG,1,img);
    gsp_st(c,obj+D::OSIZE,1,gsp_ld(c,img,1));
    gsp_st(c,obj+D::OSAG,1,gsp_ld(c,img+I::ISAG,1));
    gsp_wr(c,obj+D::OCTRL+7,5,gsp_rd(c,img+I::ICTRL+7,5));
    c->fs[0]=16; c->fe[0]=1;
    return true;
}

bool show_half(gsp_t *c,uint32_t resume)
{
    const auto callback=c->r[A1];
    set_result_flags(c,callback);
    c->r[A14]=resume; // EXGPC returns through A14 and leaves the stack untouched.
    return callback==rope.image ? set_rope_image(c) : gsp_run_until(c,callback,resume)!=0;
}

bool show_frame(gsp_t *c)
{
    auto &r=c->r;
    native::hit(frame);
    r[A14]=rd_word(c,r[A8]+D::OID);
    gsp_st(c,r[A5]+R::PD_SQCNT,0,r[A7]);
    if (r[A14] & (1u<<eq::game::SUBHORZ_BIT)) {
        native::hit(single);
        r[A0]=r[A4]=gsp_ld(c,r[A6],1);
    } else {
        native::hit(pair);
        r[A7]=gsp_ld(c,r[A6],1);
        r[A0]=gsp_ld(c,r[A7],1); r[A7]+=c->fs[1];
        r[A4]=gsp_ld(c,r[A7],1);
    }
    r[A6]+=c->fs[1];
    if (!show_half(c,rope.after_top)) return false;
    r[A8]=gsp_ld(c,r[A5]+R::PD_OBJ2,1);
    r[A0]=r[A4];
    if (!show_half(c,rope.after_bottom)) return false;
    gsp_st(c,r[A5]+R::PD_SQPTR,1,r[A6]);
    return true;
}
}

bool update_rope(gsp_t *c)
{
    auto &r=c->r;
    const auto data=r[A5];
    r[A6]=rd_word(c,data+R::PD_SQCNT);
    set_result_flags(c,r[A6]);
    if (!r[A6]) { native::hit(idle); return true; }
    r[A8]=gsp_ld(c,data,1); set_result_flags(c,r[A8]);
    if (!r[A8]) { native::hit(idle); return true; }
    r[A6]=gsp_sub(c,r[A6],1,0);
    if (r[A6]) {
        native::hit(hold);
        gsp_st(c,data+R::PD_SQCNT,0,r[A6]);
        return true;
    }
    for (;;) {
        r[A6]=gsp_ld(c,data+R::PD_SQPTR,1);
        r[A7]=rd_word(c,r[A6]); r[A6]+=c->fs[0];
        if (int32_t(r[A7])>0) return show_frame(c);
        if (r[A7]) {
            native::hit(redirect);
            gsp_st(c,data+R::PD_SQPTR,1,gsp_ld(c,r[A6],1));
            continue;
        }
        r[A6]=gsp_sub(c,rd_word(c,data+R::PD_SCCNT),1,0);
        if (!r[A6]) {
            do {
                native::hit(advance);
                r[A6]=gsp_add(c,gsp_ld(c,data+R::PD_SCPTR,1),48,0);
                gsp_st(c,data+R::PD_SCPTR,1,r[A6]);
                r[A6]=rd_word(c,r[A6]); set_result_flags(c,r[A6]);
                if (!r[A6]) {
                    native::hit(end);
                    r[A14]=0;
                    // The long store clears the frame count together with the script priority.
                    gsp_st(c,data+R::PD_SQCNT,1,0);
                    return true;
                }
                if (int32_t(r[A6])>0) break;
                native::hit(script_jump);
                r[A6]=gsp_ld(c,data+R::PD_SCPTR,1);
                gsp_st(c,data+R::PD_SCPTR,1,gsp_ld(c,r[A6]+16,1));
            } while (true);
        }
        native::hit(repeat);
        gsp_st(c,data+R::PD_SCCNT,0,r[A6]);
        r[A6]=gsp_ld(c,gsp_ld(c,data+R::PD_SCPTR,1)+16,1);
        gsp_st(c,data+R::PD_SQPTR,1,r[A6]);
    }
}

void bind_rope_animation(const Symbols &s)
{
    rope={s("fastanic"),s("ERRORLOG"),s("ROPES::__blk64#rope_common.after_a14.1"),
          s("ROPES::__blk64#rope_common.after_a14.2")};
}

bool register_rope_animation(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_rope_animation(s);
    const auto tick=s("rope_update");
    if (!error.empty()) return false;
    if (!gsp_native_register(tick,1,[](gsp_t *c){if (update_rope(c)) c->pc=c->r[A10]; return 1;},"rope_update") ||
        !gsp_native_register(rope.image,1,[](gsp_t *c){if (set_rope_image(c)) c->pc=c->r[A14]; return 1;},"fastanic")) {
        error="cannot register rope animation";
        return false;
    }
    return true;
}
}

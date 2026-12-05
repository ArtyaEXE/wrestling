// The translated bank entries retain the scratch state and diagnostics as they create a bank's two halves, accept new scripts by priority, and tick its four tracks.
#include "game/rope_task.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace R=eq::ropes_asm;
struct { uint32_t master,side_start,front,reduce,update,image,sleep,suicide,ready,tick,after_update,after_sprite[2]; } bank;
using namespace rope_task;
native::Probe other("ropes #tightloop: a9 not rope_update");

void clear_track(gsp_t *c,uint32_t track)
{
    for (auto off : {R::PD_OBJ2,R::PD_SCPTR,R::PD_SQPTR}) gsp_st(c,track+off,1,0);
    for (auto off : {R::PD_SCCNT,R::PD_SQCNT,R::PD_PRIORITY}) gsp_st(c,track+off,0,0);
}

int start_rope_bank(gsp_t *c)
{
    auto &r=c->r;
    r[A11]=bank.master+r[A11]*32;
    const auto first=r[A13]+R::PDBLKSTART, shadow=first+3*R::PDBLKSIZ;
    r[A14]=0;
    gsp_st(c,r[A13]+eq::mproc::PDATA,1,0);
    gsp_st(c,shadow,1,0); clear_track(c,shadow);
    r[A10]=gsp_ld(c,r[A11],1);
    for (unsigned half=0;half<2;++half) {
        r[A9]=gsp_add(c,r[A13],R::PDBLKSTART,0);
        for (;;) {
            r[A2]=gsp_ld(c,r[A10],1); r[A10]+=c->fs[1];
            set_result_flags(c,r[A2]);
            if (!r[A2]) break;
            for (int reg : {A4,A5,A0,A1,A3}) { r[reg]=rd_word(c,r[A10]); r[A10]+=c->fs[0]; }
            r[A4]|=eq::sys::DMAWNZ | eq::display::M_3D;
            r[A6]=0; r[A7]=0;
            r[A0]=(r[A0]+104)<<16;
            r[A1]=gsp_sla(c,r[A1]-258,16);
            gsp_push(c,bank.after_sprite[half]);
            if (!begin_object(c)) return 1;
            gsp_pop(c);
            if (half) gsp_st(c,r[A9]+R::PD_OBJ2,1,r[A8]);
            else {
                gsp_st(c,r[A9],1,r[A8]);
                r[A8]=0;
                clear_track(c,r[A9]);
            }
            r[A9]=gsp_add(c,r[A9],R::PDBLKSIZ,0);
        }
    }
    native::hit(built);
    return sleep(c,bank.sleep,2,bank.ready);
}

int next_tick(gsp_t *c) { return sleep(c,bank.sleep,1,bank.tick); }

int after_creation(gsp_t *c)
{
    auto &r=c->r;
    r[A14]=rd_word(c,bank.reduce); set_result_flags(c,r[A14]);
    if (r[A14]) {
        gsp_sub(c,r[A11],bank.side_start,0);
        if (c->n ^ c->v) {
            native::hit(discarded);
            r[A0]=bank.front; set_result_flags(c,r[A0]);
            r[A14]=0; c->z=1;
            gsp_st(c,r[A0],1,0); r[A0]+=c->fs[1];
            gsp_st(c,r[A0],1,0);
            return die(c,bank.suicide);
        }
    }
    r[A9]=bank.update; set_result_flags(c,r[A9]);
    return next_tick(c);
}

int run_bank(gsp_t *c)
{
    auto &r=c->r;
    native::hit(ticking);
    r[A5]=gsp_add(c,r[A13],R::PDBLKSTART,0);
    r[A1]=bank.image; r[A3]=R::PDBLKSIZ; r[A2]=4;
    do {
        const auto callback=r[A9];
        set_result_flags(c,callback);
        r[A10]=bank.after_update;
        if (callback==bank.update) {
            if (!update_legacy_rope(c)) return 1;
        } else {
            native::hit(other);
            if (!gsp_run_until(c,callback,r[A10])) return 1;
        }
        r[A5]=gsp_add(c,r[A5],r[A3],0);
    } while (--r[A2]);
    return next_tick(c);
}

int take_command(gsp_t *c)
{
    auto &r=c->r;
    native::hit(ordered);
    r[A0]=gsp_ld(c,r[A13]+eq::mproc::PDATA,1);
    auto track=r[A13]+R::PDBLKSTART;
    for (unsigned i=0;i<4;++i,track+=R::PDBLKSIZ) {
        if (i==3) {
            r[A14]=gsp_ld(c,track,1); set_result_flags(c,r[A14]);
            if (!r[A14]) { native::hit(absent); break; }
        }
        r[A14]=rd_word(c,r[A0]); r[A0]+=c->fs[0];
        r[A1]=gsp_ld(c,r[A0],1); r[A0]+=c->fs[1];
        r[A2]=rd_word(c,track+R::PD_PRIORITY);
        gsp_sub(c,r[A2],r[A14],0);
        if (!c->z && !(c->n ^ c->v)) { native::hit(lower); continue; }
        native::hit(accepted);
        gsp_st(c,track+R::PD_PRIORITY,0,r[A14]);
        gsp_st(c,track+R::PD_SCPTR,1,r[A1]);
        r[A2]=rd_word(c,r[A1]); r[A1]+=c->fs[0]; set_result_flags(c,r[A2]);
        gsp_st(c,track+R::PD_SCCNT,0,r[A2]);
        r[A2]=gsp_ld(c,r[A1],1); r[A1]+=c->fs[1]; set_result_flags(c,r[A2]);
        gsp_st(c,track+R::PD_SQPTR,1,r[A2]);
        r[A2]=1; gsp_st(c,track+R::PD_SQCNT,0,r[A2]);
    }
    return next_tick(c);
}
}

template<RopeWake Wake, int (*Legacy)(gsp_t *)>
int rope_entry(gsp_t *c)
{
    if (c->running_slice == GSP_DIRECT_TASK && owns_process_frame(c)) return run_rope_task(c, Wake);
    return Legacy(c);
}

bool register_rope_process(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_rope_task(s); bind_legacy_rope_animation(s);
    bank={s("__blk1#master_table"),s("__blk1#siderope_start"),s("front_rproc"),s("reduce_bog"),
          s("rope_update"),s("fastanic"),s("PRCSLP"),s("SUCIDE"),s("ROPES::__blk1.create_done.wake"),
          s("ROPES::__blk1.main_loop.wake"),s("ROPES::__blk1#tightloop.after_a10"),
          {s("ROPES::__blk1#no_flip.after_beginobj"),s("ROPES::__blk1#no_flip2.after_beginobj")}};
    const auto start=s("rope"), change=s("new_command_wake");
    if (!error.empty()) return false;
    if (!register_native_entry(start, rope_entry<RopeWake::create, start_rope_bank>,"rope") || !register_native_entry(change, rope_entry<RopeWake::order, take_command>,"new_command_wake") ||
        !register_native_entry(bank.ready, rope_entry<RopeWake::created, after_creation>,"rope: creation wake") ||
        !register_native_entry(bank.tick, rope_entry<RopeWake::tick, run_bank>,"rope: tick")) {
        error="cannot register rope bank process";
        return false;
    }
    return true;
}
}

// WRESTLE2.ASM diverts an active recovery meter to slide_offscr.
#include "game/getup_meter.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
uint32_t slide_offscreen;
native::Probe idle("getup control: no recovery time"), dizzy("getup control: dizzy"), absent("getup control: no meter"),
    transferred("getup control: transfer"), extended("getup control: extend recovery"), early("getup control: below threshold");

bool extend_recovery(gsp_t *c)
{
    auto &r = c->r;
    save_register(c,r[A14]);
    const auto time = r[A13] + P::GETUP_TIME;
    r[A14] = rd_word(c,time);
    gsp_sub(c,r[A14],20,0);
    if (c->n ^ c->v) native::hit(early);
    else {
        native::hit(extended);
        r[A14] = gsp_add(c,r[A14],r[A0],0);
        gsp_st(c,time,0,r[A14]);
    }
    r[A14] = restore_register(c);
    return true;
}
template<bool (*Routine)(gsp_t *)>
int entry(gsp_t *c) { return Routine(c) ? returns(c) : 1; }
}

bool hide_getup_meter(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c,r[A13] + P::GETUP_TIME);
    set_result_flags(c,r[A0]);
    if (!r[A0]) { native::hit(idle); return true; }
    r[A0] = rd_word(c,r[A13] + P::PLYR_DIZZY);
    set_result_flags(c,r[A0]);
    if (r[A0]) { native::hit(dizzy); return true; }
    r[A0] = gsp_ld(c,r[A13] + P::METER_PROC,1);
    set_result_flags(c,r[A0]);
    if (!r[A0]) { native::hit(absent); return true; }

    native::hit(transferred);
    for (int reg : {A8,A9,A10}) gsp_push(c,r[reg]);
    r[A8] = gsp_ld(c,r[A0] + eq::mproc::PA8,1);
    r[A9] = gsp_ld(c,r[A0] + eq::mproc::PA9,1);
    r[A10] = gsp_ld(c,r[A0] + eq::mproc::PA10,1);
    r[A1] = eq::game::GETUP_PID;
    r[A7] = slide_offscreen;
    set_result_flags(c,r[A7]);
    if (!call_cpp<transfer_process>(c)) return false;
    for (int reg : {A10,A9,A8}) r[reg] = gsp_pop(c);
    return true;
}

bool hide_other_getup_meter(gsp_t *c)
{
    save_register(c,c->r[A13]);
    c->r[A13] = c->r[A9];
    set_result_flags(c,c->r[A13]);
    if (!call_cpp<hide_getup_meter>(c)) return false;
    c->r[A13] = restore_register(c);
    return true;
}

void bind_getup_control(const Symbols &s)
{
    bind_process_lists(s);
    slide_offscreen = s("slide_offscr");
}

bool register_getup_control(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_getup_control(s);
    const auto hide = s("ditch_getup_meter"), other = s("ditch_getup_meter_a9"), extend = s("inc_getup_time");
    if (!error.empty()) return false;
    if (!gsp_native_register(hide,1,entry<hide_getup_meter>,"ditch_getup_meter") ||
        !gsp_native_register(other,1,entry<hide_other_getup_meter>,"ditch_getup_meter_a9") ||
        !gsp_native_register(extend,1,entry<extend_recovery>,"inc_getup_time")) {
        error = "cannot register getup meter control";
        return false;
    }
    return true;
}
}

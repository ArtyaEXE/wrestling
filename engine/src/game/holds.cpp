// DOINK.ASM: all wrestlers check the held player's three button counters for a reversal.
#include "game/holds.h"
#include "game/announcer_queue.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
native::Probe few("bozo_check: too few presses"), trapped("bozo_check: immobilized"), reversed("bozo_check: reversal");
}

bool try_hold_reversal(gsp_t *c, uint32_t wrestler)
{
    namespace P = eq::plyr;
    auto &r = c->r;
    r[A0] = rd_word(c,wrestler+P::SPUNCHB_COUNT);
    r[A1] = gsp_add(c,rd_word(c,wrestler+P::SKICKB_COUNT),r[A0],0);
    r[A2] = gsp_add(c,rd_word(c,wrestler+P::BLOCKB_COUNT),r[A1],0);
    gsp_sub(c,r[A2],18,0);
    if (c->n ^ c->v) { native::hit(few); c->c = 0; return true; }
    r[A14] = rd_word(c,wrestler+P::IMMOBILIZE_TIME);
    set_result_flags(c,r[A14]);
    if (r[A14]) { native::hit(trapped); c->c = 0; return true; }

    native::hit(reversed);
    const auto flags = rd_word(c,wrestler+P::STATUS_FLAGS);
    gsp_st(c,wrestler+P::STATUS_FLAGS,0,flags | P::M_SMART_ATTACK);
    r[A0] = gsp_ld(c,wrestler+P::WHOHITME,1);
    gsp_st(c,wrestler+P::SMART_TARGET,1,r[A0]);
    set_result_flags(c,r[A0]);
    r[A14] = 32;
    gsp_st(c,r[A0]+P::IMMOBILIZE_TIME,0,r[A14]);
    if (!call_cpp<stop_endless_sound>(c)) return false;
    c->c = 1;
    return true;
}

bool check_hold_reversal(gsp_t *c) { return try_hold_reversal(c, c->r[A13]); }

bool register_hold_reversal(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_endless_sound(s);
    const auto entry=s("bozo_check");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry,1,[](gsp_t *c){return check_hold_reversal(c) ? returns(c) : 1;},"bozo_check")) {
        error="cannot register hold reversal";
        return false;
    }
    return true;
}
}

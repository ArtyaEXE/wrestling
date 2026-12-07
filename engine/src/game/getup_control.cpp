// GETUP.ASM recovery rules and the WRESTLE2.ASM recovery meter.
#include "game/fighter_motion.h"
#include "game/announcer_queue.h"
#include "game/getup_meter.h"
#include "game/mproc.h"
#include "game/wrestler_hit.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
uint32_t slide_offscreen, legacy_recovery_table, getup_comment;
native::Probe already_set("getup time: existing timer"), delayed("getup time: delayed meter"),
    speech("getup time: speech callback"), silent("getup time: silent attack");
native::Probe idle("getup control: no recovery time"), dizzy("getup control: dizzy"), absent("getup control: no meter"),
    transferred("getup control: transfer"), extended("getup control: extend recovery"), early("getup control: below threshold");

enum class Recovery { silent, commentary, knockdown };

// GETUP uses the same duration for every wrestler. The four knockdowns also queue commentary.
constexpr Recovery recovery_rule(uint32_t mode)
{
    switch (mode) {
    case P::AMODE_FLYKICK: case P::AMODE_URN: case P::AMODE_BIGBOOT: case P::AMODE_BIGKNEE:
        return Recovery::knockdown;
    case P::AMODE_KICK: case P::AMODE_UPRCUT: case P::AMODE_CLINE: case P::AMODE_BLBOWDROP:
    case P::AMODE_BSTOMP: case P::AMODE_HAMMER: case P::AMODE_SHNSPDKIK2: case P::AMODE_UPRCUT2:
        return Recovery::commentary;
    default: return Recovery::silent;
    }
}

bool legacy_set_getup_time(gsp_t *c) { return set_strike_recovery(c, {c->r[A10], c->r[A13]}); }

bool extend_recovery(gsp_t *c)
{
    auto &r = c->r;
    save_register(c,r[A14]);
    const auto time = r[A13] + P::GETUP_TIME;
    r[A14] = rd_word(c,time);
    gsp_sub(c,r[A14],20,0);
    if (static_cast<int32_t>(r[A14]) < 20) native::hit(early);
    else {
        native::hit(extended);
        r[A14] = gsp_add(c,r[A14],r[A0],0);
        store_field(c,time,0,r[A14]);
    }
    r[A14] = restore_register(c);
    return true;
}
template<bool (*Routine)(gsp_t *)>
int entry(gsp_t *c) { return Routine(c) ? returns(c) : 1; }

template<bool Original>
uint32_t meter_to_hide(gsp_t *c, uint32_t fighter)
{
    const auto observe = [c](uint32_t value) {
        if constexpr (Original) set_result_flags(c, c->r[A0] = value);
        return value;
    };
    if (!observe(fighter_word(c, fighter, FighterWord::getup_time))) { native::hit(idle); return 0; }
    if (observe(fighter_word(c, fighter, FighterWord::dizzy))) { native::hit(dizzy); return 0; }
    const auto address = fighter + P::METER_PROC;
    const auto meter = observe(Original ? load_field(c, address, 1) : rd_long(c, address));
    if (!meter) native::hit(absent);
    return meter;
}
}

bool set_strike_recovery(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto time_field = actors.victim + P::GETUP_TIME;
    const auto previous = rd_word(c, time_field);
    set_result_flags(c, r[A14] = previous);
    if (previous) {
        native::hit(already_set);
        return true;
    }

    const auto attack = fighter_word(c, actors.attacker, FighterWord::attack_mode);
    const auto wrestler = fighter_word(c, actors.victim, FighterWord::character);
    if (attack > P::AMODE_GUTPUSH || wrestler >= 10) {
        fault(c, program_counter(c), "invalid strike recovery rule");
        return false;
    }
    const auto recovery = recovery_rule(attack);
    const auto time = recovery == Recovery::knockdown ? eq::game::STAY_TIME : 0u;
    wr_word(c, time_field, time);
    // Every original indexed duration address is in range, without carry.
    c->c = 0;
    const auto delay = rd_word(c, actors.victim + P::DELAY_METER);
    set_result_flags(c, delay);
    if (delay) {
        native::hit(delayed);
        return true;
    }
    if (recovery == Recovery::silent) {
        native::hit(silent);
        return true;
    }

    native::hit(speech);
    // Retain the original depth and task locals for the announcer and save states.
    for (int reg : {A0, A1, A8}) push_word(c, r[reg]);
    r[A1] = wrestler * 16;
    r[A8] = legacy_recovery_table + attack * 64;
    set_result_flags(c, r[A0] = getup_comment);
    const ActorFrame actor(c, actors.victim, 0);
    const auto caller_attack = r[A10];
    r[A10] = actors.attacker;
    const bool queued = call_cpp<start_getup_comment>(c);
    r[A10] = caller_attack;
    if (!queued) return false;
    for (int reg : {A8, A1, A0}) r[reg] = pop_word(c);
    return true;
}

void bind_getup_time(const Symbols &s)
{
    bind_getup_comment(s);
    getup_comment = s("MAYBE_GIDDUP");
    legacy_recovery_table = s("__blk185#hit_table");
}

bool hide_getup_meter(gsp_t *c)
{
    auto &r = c->r;
    if (!meter_to_hide<true>(c, r[A13])) return true;

    native::hit(transferred);
    for (int reg : {A8,A9,A10}) push_word(c,r[reg]);
    r[A8] = load_field(c,r[A0] + eq::mproc::PA8,1);
    r[A9] = load_field(c,r[A0] + eq::mproc::PA9,1);
    r[A10] = load_field(c,r[A0] + eq::mproc::PA10,1);
    r[A1] = eq::game::GETUP_PID;
    r[A7] = slide_offscreen;
    set_result_flags(c,r[A7]);
    if (!call_cpp<transfer_process>(c)) return false;
    for (int reg : {A10,A9,A8}) r[reg] = pop_word(c);
    return true;
}

bool withdraw_wrestler_meter(gsp_t *c, uint32_t fighter, bool original_caller)
{
    if (original_caller) return call_cpp<hide_getup_meter>(c);
    const auto slot = meter_to_hide<false>(c, fighter);
    if (!slot) return true;
    auto args = load_process_locals(c, slot);
    // The transfer replaces A8 through A10 from the saved task and inherits A11.
    args.a11 = current_process_locals(c).a11;
    if (!try_restart_process(c, slot, eq::game::GETUP_PID, slide_offscreen, args)) {
        const ActorFrame actor(c, fighter, 0);
        return call_cpp<hide_getup_meter>(c);
    }
    native::hit(transferred);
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
    bind_getup_time(s);
    const auto start = s("set_getup_time");
    const auto hide = s("ditch_getup_meter"), other = s("ditch_getup_meter_a9"), extend = s("inc_getup_time");
    if (!error.empty()) return false;
    if (!register_native_entry(start,entry<legacy_set_getup_time>,"set_getup_time") ||
        !register_native_entry(hide,entry<hide_getup_meter>,"ditch_getup_meter") ||
        !register_native_entry(other,entry<hide_other_getup_meter>,"ditch_getup_meter_a9") ||
        !register_native_entry(extend,entry<extend_recovery>,"inc_getup_time")) {
        error = "cannot register getup meter control";
        return false;
    }
    return true;
}
}

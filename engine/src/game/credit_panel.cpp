// LIFEBAR.ASM displays free play or the two low decimal digits of the cabinet's credit count.
#include "game/lifebar.h"
#include "game/cmos.h"
#include "game/decimal.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace L = eq::lifebar_asm;
constexpr auto credit_id = eq::game::CLSDEAD | eq::game::CREDITID;
struct {
    uint32_t force, state, plate, digits, free_play, credit, units_caller, tens_caller, label_caller;
} panel;
native::Probe hidden("credit panel: hidden in this state"), reset("credit panel: reset meter counters"),
    digits("credit panel: two digits"), free_play("credit panel: free play label"), started("credit panel: initial plate");

bool make_plate(gsp_t *c)
{
    c->r[A0] = panel.plate;
    set_result_flags(c, c->r[A0]);
    return call_cpp<begin_table_object>(c);
}

bool make_part(gsp_t *c, unsigned x, uint32_t caller, bool set_style)
{
    auto &r = c->r;
    r[A0] = x << 16; r[A1] = 6u << 16;
    set_result_flags(c, r[A1]);
    if (set_style) {
        r[A3] = 0x1901; // Credit text shares the plate's foreground layer.
        r[A4] = eq::sys::DMAWNZ | eq::display::M_SCRNREL;
        r[A5] = credit_id;
        set_result_flags(c, r[A5]);
        r[A6] = r[A7] = 0; c->z = 1;
    }
    push_word(c, caller);
    if (!begin_object(c)) return false;
    pop_word(c);
    return true;
}

bool visible_in_state(gsp_t *c, bool &notify_meter)
{
    auto &r = c->r;
    r[A0] = rd_word(c, panel.force);
    if (r[A0]) { notify_meter = true; return true; }
    r[A0] = rd_word(c, panel.state);
    for (auto state : {eq::game::INSELECT,eq::game::INPARTY,eq::game::INPREGAME,eq::game::INPREGAME2})
        if (!gsp_sub(c, r[A0], state, 0)) return true;
    r[A0] = gsp_sub(c, r[A0], eq::game::INGAME, 0);
    notify_meter = !r[A0];
    return notify_meter;
}

bool draw_credit_info(gsp_t *c)
{
    auto &r = c->r;
    bool notify_meter = false;
    if (!visible_in_state(c, notify_meter)) { native::hit(hidden); return true; }
    if (notify_meter) {
        Frame call(c);
        if (find_other_process(c, eq::game::METER_PID, ~0u)) {
            native::hit(reset);
            r[A1] = 0;
            for (auto offset : {L::P1CNTR,L::P2CNTR}) store_field(c, r[A0] + offset, 0, 1);
            for (auto offset : {L::P1STATE,L::P2STATE}) store_field(c, r[A0] + offset, 0, 0);
        }
    }
    { Frame call(c); delete_objects_by_id(c, credit_id); }
    if (!make_plate(c)) return false;
    r[A10] = panel.free_play;
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJFREPL}})) return false;
    if (r[A0] != 0) native::hit(free_play);
    else {
        native::hit(digits);
        r[A10] = panel.credit;
        if (!call_cpp<available_credits>(c)) return false;
        c->c = 0;
        set_result_flags(c, r[A0] = pack_decimal(r[A0]));
        r[A9] = r[A0];
        r[A0] = gsp_add(c, (r[A0] & 15) * 32, panel.digits, 0);
        r[A2] = load_field(c, r[A0], 1);
        if (!make_part(c, 216, panel.units_caller, true)) return false;
        r[A9] = gsp_add(c, ((r[A9] >> 4) & 15) * 32, panel.digits, 0);
        r[A2] = load_field(c, r[A9], 1);
        if (!make_part(c, 211, panel.tens_caller, false)) return false;
    }
    r[A2] = r[A10];
    return make_part(c, 179, panel.label_caller, true);
}
}

bool redraw_credit_panel(gsp_t *c)
{
    for (int reg : {A8,A9,A10}) push_word(c,c->r[reg]);
    if (!draw_credit_info(c)) return false;
    for (int reg : {A10,A9,A8}) c->r[reg] = pop_word(c);
    return true;
}

bool start_credit_panel(gsp_t *c)
{
    native::hit(started);
    return make_plate(c) && call_cpp<redraw_credit_panel>(c);
}

void bind_credit_panel(const Symbols &s)
{
    bind_object_lists(s); bind_process_lists(s);
    panel = {s("SHOW_CRD_FLAG"), s("GAMSTATE"), s("__blk355#plate"), s("__blk355#numfont"), s("freeply"), s("credit"),
             s("LIFEBAR::__blk355#cont.after_beginobj.1"), s("LIFEBAR::__blk355#cont.after_beginobj.2"),
             s("LIFEBAR::__blk355#freep.after_beginobj")};
}

bool register_credit_panel(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_credit_panel(s);
    const auto start = s("start_credbox"), update = s("update_credit_msg");
    if (!error.empty()) return false;
    if (!register_native(start,1,[](gsp_t *c){return start_credit_panel(c) ? returns(c) : 1;},"start_credbox") ||
        !register_native(update,1,[](gsp_t *c){return redraw_credit_panel(c) ? returns(c) : 1;},"update_credit_msg")) {
        error = "cannot register credit panel";
        return false;
    }
    return true;
}
}

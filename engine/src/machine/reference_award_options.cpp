// AWARD.ASM: slide the selected player's powerup bars onto the screen.
#include "game/award_icons.h"
#include "game/held_controls.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/player_hints.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
uint32_t hints[2];
native::Probe hint_disabled("dufus_msg_off: human"), hint_drone("dufus_msg_off: drone");
struct { uint32_t objects, sleeper, wake, after_return; } bars;
constexpr uint32_t left_id = eq::game::TYPVELALWAYS + 0x10, right_id = left_id + 1;
constexpr uint32_t travel = 125, speed = 25; // PU_LEND_X, PU_BAR_VELOCITY
native::Probe slide("move_pu_bars_on: a tick"), moved("move_pu_bars_on: matched object"),
              finished("move_pu_bars_on: returned");

struct {
    uint32_t status, finishing, requests, labels, bar, blue, red, font, close_flag, wait, finish_wake, close_wake, die;
} options;
native::Probe inactive("award options: inactive player"), finisher("award options: waiting for finisher"),
              row("award options: bonus row"), visible("award options: waiting to close");

int wait_to_close(gsp_t *c)
{
    native::hit(visible);
    return sleep(c, bars.sleeper, 1, options.close_wake);
}

int move_bars(gsp_t *c)
{
    native::hit(slide);
    auto slot = rd_long(c, bars.objects);
    while (slot) {
        c->r[A1] = rd_word(c, slot + eq::display::OID);
        if (!gsp_sub(c, c->r[A1], c->r[A9], 0)) {
            native::hit(moved);
            const auto position = slot + eq::display::OXPOS;
            c->r[A1] = gsp_add(c, rd_word(c, position), c->r[A10], 0);
            wr_word(c, position, c->r[A1]);
        }
        slot = rd_long(c, slot);
    }
    c->r[A14] = 0;
    GSP_NZ(c, 0);
    c->v = 0;
    return sleep(c, bars.sleeper, 1, bars.wake);
}

int start_bars(gsp_t *c)
{
    // PUSHP: these four locals survive all five sleeps of the JSRP call.
    for (auto reg : {A8, A9, A10, A11}) {
        c->r[A12] -= 32;
        wr_long(c, c->r[A12], c->r[reg]);
    }
    c->r[A11] = travel;
    const bool right = c->r[A8] != 0;
    c->r[A9] = right ? right_id : left_id;
    c->r[A10] = right ? gsp_sub(c, 0, speed, 0) : speed;
    return move_bars(c);
}

int resume_bars(gsp_t *c)
{
    c->r[A11] = gsp_sub(c, c->r[A11], speed, 0);
    if (c->r[A11]) return move_bars(c);
    native::hit(finished);
    for (auto reg : {A11, A10, A9, A8}) {
        c->r[reg] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = bars.after_return; // EXGPC in RETP
    return c->pc == options.wait ? wait_to_close(c) : 1;
}

bool make_bonus_sprite(gsp_t *c, bool text)
{
    const bool right = c->r[A8] != 0;
    const auto x = text ? (right ? 400 + travel / 2 : 0u - travel / 2) : (right ? 399u : 0u);
    c->r[A0] = x << 16;
    c->r[A1] = c->r[A11];
    c->r[A2] = text ? rd_long(c, options.labels + 32*c->r[A10]) : options.bar;
    c->r[A3] = text ? 0x1810 : 0x1800;
    c->r[A4] = eq::sys::DMAWNZ | eq::display::M_3D | eq::display::M_SCRNREL;
    if (!text && !right) c->r[A4] |= eq::display::M_FLIPH;
    c->r[A5] = right ? right_id : left_id;
    c->r[A6] = c->r[A7] = 0;
    c->r[B0] = text ? options.font : (right ? options.red : options.blue); // BEGINOBJP palette
    gsp_push(c, c->r[A8]);
    if (!call_cpp<begin_palette_object>(c)) return false;
    c->r[A8] = gsp_pop(c);
    GSP_NZ(c, c->r[A8]);
    c->v = 0;
    return true;
}

int finish_move_check(gsp_t *c)
{
    c->r[A14] = rd_word(c, options.finishing);
    GSP_NZ(c, c->r[A14]);
    c->v = 0;
    if (c->r[A14]) {
        native::hit(finisher);
        return sleep(c, bars.sleeper, 10, options.finish_wake);
    }
    c->r[A11] = 210u << 16;
    c->r[A9] = rd_long(c, options.requests + 32*c->r[A8]);
    for (c->r[A10] = eq::game::NUM_POWERUPS - 1; static_cast<int32_t>(c->r[A10]) >= 0; --c->r[A10]) {
        if (!(c->r[A9] & (1u << c->r[A10]))) continue;
        native::hit(row);
        if (!make_bonus_sprite(c, false) || !make_bonus_sprite(c, true)) return 1;
        c->r[A11] -= 15u << 16;
    }
    // JSRP move_pu_bars_on: its return is saved on the process stack throughout the slide.
    c->r[A7] = options.wait;
    c->c = 0;
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], c->r[A7]);
    return start_bars(c);
}

int start_options(gsp_t *c)
{
    c->r[A9] = rd_word(c, options.status);
    GSP_NZ(c, c->r[A9]);
    c->v = 0;
    c->z = !(c->r[A9] & (1u << (c->r[A8] & 31)));
    if (!c->z) return finish_move_check(c);
    native::hit(inactive);
    return die(c, options.die);
}

int check_close(gsp_t *c)
{
    c->r[A14] = rd_word(c, options.close_flag);
    GSP_NZ(c, c->r[A14]);
    c->v = 0;
    return c->z ? wait_to_close(c) : die(c, options.die);
}
namespace D = eq::display;
namespace G = eq::game;

int sleep_ticks(gsp_t *c, uint32_t ticks, uint32_t wake) { return sleep(c, bars.sleeper, ticks, wake); }

bool zero(gsp_t *c, uint32_t value)
{
    set_result_flags(c, value);
    return c->z;
}

struct {
    uint32_t show, die, instant, player_options;
    uint32_t shown_wake, wait_wake;
} o;
native::Probe p_options("show_options"), p_options_off("show_options: not asked"),
    p_options_instant("show_options: instant combos"), p_options_button("show_options: a button");

int show_options(gsp_t *c)
{
    auto &r = c->r;
    if (zero(c, r[A9] = rd_word(c, o.show))) {
        native::hit(p_options_off);
        return die(c, options.die);
    }
    native::hit(p_options);
    apply_match_powerups(c);
    r[A8] = 0;
    c->z = 1;
    wr_word(c, o.die, 0);
    if (!create(c, 0, o.player_options)) return 1;
    r[A8] = 1;
    if (!create(c, 0, o.player_options)) return 1;
    if (!zero(c, r[A14] = rd_word(c, o.instant))) {
        native::hit(p_options_instant);
        for (uint32_t side : {0u, 1u}) {
            r[A10] = side;
            if (!flash_player_meter(c, r[A13], side, r[A11])) return 1;
        }
    }
    set_result_flags(c, D::TSEC);
    return sleep_ticks(c, D::TSEC, o.shown_wake);
}

int options_wait(gsp_t *c) { return sleep_ticks(c, 1, o.wait_wake); }

int options_shown(gsp_t *c)
{
    set_result_flags(c, c->r[A9] = D::TSEC * 2);
    return options_wait(c);
}

int options_tick(gsp_t *c)
{
    auto &r = c->r;
    poll_held_controls(c, HeldControls::active_buttons);
    if (!c->z) native::hit(p_options_button);
    else if (--r[A9]) return options_wait(c);
    r[A8] = 1;
    wr_word(c, o.die, 1);
    for (uint32_t id : {G::TYPVELALWAYS + 0x11, G::TYPVELALWAYS + 0x10}) {  // RPUBAROID, LPUBAROID
        Frame frame(c);
        delete_objects_by_id(c, id);
    }
    r[A8] = 0;
    c->z = 1;
    wr_word(c, o.show, 0);
    return die(c, options.die);
}

} // namespace

void bind_player_hints(const Symbols &s)
{
    hints[0] = s("p1dufus_msg_flags");
    hints[1] = s("p2dufus_msg_flags");
}

bool disable_player_hint(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A0,A2,A3}) gsp_push(c,c->r[reg]);
    gsp_sub(c, rd_word(c, r[A13] + eq::plyr::PLYRNUM), 2, 0);
    if (c->n ^ c->v) {
        native::hit(hint_disabled);
        const auto side = gsp_rd(c, r[A13] + eq::plyr::PLYR_SIDE, 8) != 0;
        r[A1] = gsp_sub(c, r[A1], 1, 0);
        const auto flags = gsp_ld(c, hints[side], 1);
        set_result_flags(c,flags);
        const auto bit = gsp_sll(c, 1, r[A1] & 31);
        const auto active = flags & ~bit;
        c->z = active == 0;
        gsp_st(c, hints[side], 1, active);
    } else native::hit(hint_drone);
    for (int reg : {A3,A2,A0}) c->r[reg]=gsp_pop(c);
    return true;
}

void disable_fighter_hint(gsp_t *c, uint32_t fighter, unsigned hint)
{
    if (static_cast<int16_t>(gsp_rd(c, fighter + eq::plyr::PLYRNUM, 16)) >= 2) {
        native::hit(hint_drone);
        return;
    }
    native::hit(hint_disabled);
    const auto side = gsp_rd(c, fighter + eq::plyr::PLYR_SIDE, 8) != 0;
    const auto bit = 1u << ((hint - 1) & 31);
    wr_long(c, hints[side], rd_long(c, hints[side]) & ~bit);
}

bool reset_player_hints(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A0]);
    save_register(c, r[A1]);
    gsp_st(c, hints[r[A0] != 0], 1, 0xf);
    r[A1] = restore_register(c);
    r[A0] = restore_register(c);
    return true;
}

void reset_fighter_hints(gsp_t *c, unsigned side)
{
    wr_long(c, hints[side != 0], 0xf);
}

bool register_award_options(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    bind_player_hints(s);
    bind_held_controls(s);
    bind_combo_counter(s);
    bind_award_display_data(s);
    o = {s("do_show_options"), s("show_options_die"), s("instant_combos_on"), s("show_player_options"),
         s("AWARD::__blk510.no.wake"), s("AWARD::__blk510.show_opt_wait.wake")};
    options = {s("PSTATUS"), s("in_finish_move"), s("p1powerup_request"), s("pu_bar_text"), s("BONUSBAR"),
               s("DPLT_B_P"), s("DPLT_R_P"), s("WINFONT"), s("show_options_die"), s("__blk526#wait_die"),
               s("AWARD::fini_wait.wake"), s("AWARD::__blk526.wait_die.wake"), s("SUCIDE")};
    bars = {s("OBJLST"), s("PRCSLP"), s("AWARD::__blk520.list_end.wake"), s("show_player_options")};
    const auto start = s("move_pu_bars_on"), disable = s("dufus_msg_off"), reset = s("reset_dufus_msgs");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(s("show_options"), show_options, "show_options") ||
        !gsp_native_register_entry(o.shown_wake, options_shown, "show_options: hold") ||
        !gsp_native_register_entry(o.wait_wake, options_tick, "show_options: wait") ||
        !gsp_native_register_entry(disable, [](gsp_t *c){ disable_player_hint(c); return returns(c); }, "dufus_msg_off") ||
        !gsp_native_register_entry(reset, [](gsp_t *c){ reset_player_hints(c); return returns(c); }, "reset_dufus_msgs") ||
        !gsp_native_register_entry(bars.after_return, start_options, "show_player_options") ||
        !gsp_native_register_entry(options.finish_wake, finish_move_check, "show_player_options: finisher") ||
        !gsp_native_register_entry(options.close_wake, check_close, "show_player_options: wait") ||
        !gsp_native_register_entry(start, start_bars, "move_pu_bars_on") ||
        !gsp_native_register_entry(bars.wake, resume_bars, "move_pu_bars_on: wake")) {
        error = "cannot register powerup bars";
        return false;
    }
    return true;
}
} // namespace wwf::game

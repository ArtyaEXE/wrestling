// AUDIT.ASM: the players-per-credit page, from the coin process to attract mode.
#include "game/display.h"
#include "game/background.h"
#include "game/palette.h"
#include "game/cmos.h"
#include "game/objects.h"
#include "game/text_render.h"
#include "game/sound_effects.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/screen_wipe.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, attract, suicide;
    uint32_t show, flip, bounds, world_x, world_y, module, modules, display, sky, scale;
    uint32_t after_page, next_routine;
    uint32_t setup, color, reveal, refresh, begin, tick, extra_tick, restart;
} credits;
struct {
    uint32_t dip, dollar, layout, spacing, free_play, paid;
} pricing;
native::Probe tick("credits screen: a tick"), pressed("credits screen: a button"), extended("credits screen: 10 s more");

int resume_caller(gsp_t *c)
{
    return finish_attract_return(c, credits.module, {AttractExit::credit_page});
}

int close_page(gsp_t *c)
{
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::close_credits);
}

int restart_attract(gsp_t *c)
{
    if (!create(c, eq::game::AMODE_PID, credits.attract)) return 1;
    return die(c, credits.suicide);
}

// AUDIT.ASM crd_updatetxt / credits_string. The paid tariff formatter belongs
// to the cabinet path. Both modes share the page, process cleanup and DIP message.
bool format_pricing(gsp_t *c)
{
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJFREPL}})) return false;
    if (c->r[A0] == 0) return call(c, pricing.paid);
    if (!call_cpp<setup_message>(c, {{A2, pricing.layout}})) return false;
    c->r[A0] = 40;
    wr_word(c, pricing.spacing, 40);
    return call_cpp<print_centered_text>(c, {{A4, pricing.free_play}});
}

bool refresh_credit_text(gsp_t *c)
{
    if (!call_cpp<remove_masked_processes>(c, {{A0, eq::game::CP_PID1}, {A1, 0xffff}})) return false;
    delete_objects_by_id(c, eq::game::TYPTEXT);
    if (!(native::in_word(c, native::kInDip, rd_long(c, pricing.dip)) & 0x40) &&
        !call_cpp<print_message>(c, {{A2, pricing.dollar}})) return false;
    push_word(c, c->r[A10]);
    if (!call_cpp<format_pricing>(c)) return false;
    c->r[A10] = pop_word(c);
    return true;
}

int refresh_page(gsp_t *c)
{
    if (!call_cpp<refresh_credit_text>(c)) return 1;
    wr_word(c, eq::gsp::HEBLNK, eq::display::HEBLNKINIT);
    return sleep(c, credits.sleep, eq::display::TSEC, credits.begin);
}

int open_page(gsp_t *c)
{
    wr_word(c, credits.show, 0);
    set_process_id(c, c->r[A13], eq::game::CP_PID1);
    if (!find_other_process(c, eq::game::CP_PID1, 0xffff)) {
        if (!set_game_display_blank(c, true)) return 1;
        return begin_screen_wipe(c, WipeCaller::open_credits);
    }
    if (rd_word(c, eq::gsp::HEBLNK) != eq::display::HEBLNKINIT ||
        static_cast<int16_t>(rd_word(c, credits.scale)) < 0)
        return c->r[A10] ? resume_caller(c) : die(c, credits.suicide);
    return sleep(c, credits.sleep, 3, credits.refresh);
}

int open_wiped(gsp_t *c)
{
    wr_word(c, credits.flip, 1);
    wr_long(c, credits.bounds, eq::display::SCRNEND);
    wr_long(c, credits.world_x, 0);
    wr_long(c, credits.world_y, 0);
    return sleep(c, credits.sleep, 2, credits.setup);
}

int setup_page(gsp_t *c)
{
    wr_long(c, credits.modules, credits.module);
    if (!call_cpp<update_main_background>(c, {{A0, credits.module}})) return 1;
    wr_word(c, credits.display, 1);
    if (!call_cpp<refresh_credit_text>(c, {{A0, 1}})) return 1;
    return sleep(c, credits.sleep, 2, credits.color);
}

template<bool Extra>
int wait_input(gsp_t *c)
{
    native::hit(tick);
    if (poll_held_controls(c) != 0) {
        native::hit(pressed);
        if (!call_cpp<play_sound_effect>(c, {{A0, eq::sound_h::bounce_snd}})) return 1;
        if (!Extra && c->r[A10]) return resume_caller(c);
        return close_page(c);
    }
    if (--c->r[A11]) return sleep(c, credits.sleep, 1, Extra ? credits.extra_tick : credits.tick);
    if constexpr (Extra) return close_page(c);
    if (c->r[A10]) return resume_caller(c);
    native::hit(extended);
    c->r[A11] = 10 * eq::display::TSEC;
    return sleep(c, credits.sleep, 1, credits.extra_tick);
}
} // namespace

int start_credit_screen(gsp_t *c)
{
    c->r[A10] = 0;
    return open_page(c);
}

int finish_attract_credit_page(gsp_t *c)
{
    c->r[A0] = eq::game::AMODE_PID;
    set_result_flags(c, c->r[A0]);
    set_process_id(c, c->r[A13], c->r[A0]);
    return finish_attract_return(c, credits.next_routine,
                                 {AttractExit::credits_first, AttractExit::credits_second, AttractExit::credits_long});
}

bool register_credit_screen(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_background_scene(s);
    bind_sound_effects(s);
    bind_held_controls(s);
    bind_process_lists(s);
    pricing = {s("_dipswitch_addr"), s("dollar_mes"), s("LN3x_setup"), s("mess_line_spacing"),
               s("__blk34#str_freeply"), s("__blk34#not_freeply")};
    credits = {s("PRCSLP"), s("attract_mode"), s("SUCIDE"),
               s("SHOW_CRD_FLAG"), s("dpageflip"), s("SCRNLR"), s("WORLDTLX"), s("WORLDTLY"), s("coinin_mod"),
               s("BAKMODS"), s("DISPLAYON"), s("IRQSKYE"), s("dtype"), s("ATTRACT::creditscreen.after_crd_scrn2"), s("show_time_date"), s("AUDIT::CRD_SCRN2.wake1"),
               s("AUDIT::CRD_SCRN2.wake2"), s("AUDIT::CRD_SCRN2.wake3"), s("AUDIT::__blk8.notinscl.wake"),
               s("AUDIT::__blk8.cont.wake"), s("AUDIT::__blk8.lp.wake"), s("AUDIT::__blk8.lp1.wake"),
               s("AUDIT::KILL_CRD.wake")};
    bind_screen_wipe(s, WipeCaller::open_credits, "CRD_SCRN2", "AUDIT::CRD_SCRN2.after_wipeout", open_wiped);
    bind_screen_wipe(s, WipeCaller::close_credits, "CRD_SCRN2", "AUDIT::KILL_CRD.after_wipeout", [](gsp_t *c) {
        return sleep(c, credits.sleep, 1, credits.restart);
    });
    bind_attract_return(AttractExit::credit_page, credits.after_page);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("creditscreen"), [](gsp_t *c) {
            clean_game_palettes(c);
            c->r[A10] = 1;
            if (!begin_attract_return(c, AttractExit::credit_page)) return invalid_presentation(c);
            return open_page(c);
        }}, {credits.after_page, finish_attract_credit_page}, {s("CRD_SCRN"), start_credit_screen}, {s("CRD_SCRN2"), open_page},
        {credits.setup, setup_page}, {credits.color, [](gsp_t *c) {
            wr_word(c, credits.sky, (4u << 10) | (4u << 5) | 7u);
            return sleep(c, credits.sleep, 2, credits.reveal);
        }}, {credits.reveal, [](gsp_t *c) {
            return set_game_display_blank(c, false) ? refresh_page(c) : 1;
        }}, {credits.refresh, refresh_page}, {credits.begin, [](gsp_t *c) {
            c->r[A11] = 4 * eq::display::TSEC;
            return sleep(c, credits.sleep, 1, credits.tick);
        }}, {credits.tick, wait_input<false>}, {credits.extra_tick, wait_input<true>}, {credits.restart, restart_attract}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : entries) {
        if (!register_native_entry(addr, fn, "credits screen")) {
            error = "cannot register credits screen";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

// AUDIT.ASM: the players-per-credit page, from the coin process to attract mode.
#include "game/mproc.h"
#include "game/screen_wipe.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, exists, buttons, sound, blank, unblank, attract, suicide, update, background;
    uint32_t show, flip, bounds, world_x, world_y, module, modules, display, sky, scale;
    uint32_t setup, color, reveal, refresh, begin, tick, extra_tick, restart;
} credits;
native::Probe tick("credits screen: a tick"), pressed("credits screen: a button"), extended("credits screen: 10 s more");

int resume_caller(gsp_t *c)
{
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = credits.module;
    return 1;
}

int close_page(gsp_t *c)
{
    if (!call(c, credits.blank)) return 1; // TODO(waits): direct display_blank.
    return begin_screen_wipe(c, WipeCaller::close_credits);
}

int restart_attract(gsp_t *c)
{
    if (!create(c, eq::game::AMODE_PID, credits.attract)) return 1;
    return die(c, credits.suicide);
}

int refresh_page(gsp_t *c)
{
    if (!call(c, credits.update)) return 1;
    wr_word(c, eq::gsp::HEBLNK, eq::display::HEBLNKINIT);
    return sleep(c, credits.sleep, eq::display::TSEC, credits.begin);
}

int open_page(gsp_t *c)
{
    wr_word(c, credits.show, 0);
    wr_word(c, c->r[A13] + eq::mproc::PROCID, eq::game::CP_PID1);
    if (!call(c, credits.exists, {{A0, eq::game::CP_PID1}, {A1, 0xffff}})) return 1;
    if (c->z) {
        if (!call(c, credits.blank)) return 1; // TODO(waits): direct display_blank.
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
    if (!call(c, credits.background, {{A0, credits.module}})) return 1;
    wr_word(c, credits.display, 1);
    if (!call(c, credits.update, {{A0, 1}})) return 1;
    return sleep(c, credits.sleep, 2, credits.color);
}

template<bool Extra>
int wait_input(gsp_t *c)
{
    native::hit(tick);
    if (!call(c, credits.buttons)) return 1; // TODO(idle_loops): direct get_all_buttons_cur2.
    if (!c->z) {
        native::hit(pressed);
        if (!call(c, credits.sound, {{A0, eq::sound_h::bounce_snd}})) return 1;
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

bool register_credit_screen(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_lists(s);
    credits = {s("PRCSLP"), s("EXISTP"), s("get_all_buttons_cur2"), s("triple_sound"), s("display_blank"),
               s("display_unblank"), s("attract_mode"), s("SUCIDE"), s("crd_updatetxt"), s("BGND_UD1"),
               s("SHOW_CRD_FLAG"), s("dpageflip"), s("SCRNLR"), s("WORLDTLX"), s("WORLDTLY"), s("coinin_mod"),
               s("BAKMODS"), s("DISPLAYON"), s("IRQSKYE"), s("dtype"), s("AUDIT::CRD_SCRN2.wake1"),
               s("AUDIT::CRD_SCRN2.wake2"), s("AUDIT::CRD_SCRN2.wake3"), s("AUDIT::__blk8.notinscl.wake"),
               s("AUDIT::__blk8.cont.wake"), s("AUDIT::__blk8.lp.wake"), s("AUDIT::__blk8.lp1.wake"),
               s("AUDIT::KILL_CRD.wake")};
    bind_screen_wipe(s, WipeCaller::open_credits, "CRD_SCRN2", "AUDIT::CRD_SCRN2.after_wipeout", open_wiped);
    bind_screen_wipe(s, WipeCaller::close_credits, "CRD_SCRN2", "AUDIT::KILL_CRD.after_wipeout", [](gsp_t *c) {
        return sleep(c, credits.sleep, 1, credits.restart);
    });
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("CRD_SCRN"), start_credit_screen}, {s("CRD_SCRN2"), open_page},
        {credits.setup, setup_page}, {credits.color, [](gsp_t *c) {
            wr_word(c, credits.sky, (4u << 10) | (4u << 5) | 7u);
            return sleep(c, credits.sleep, 2, credits.reveal);
        }}, {credits.reveal, [](gsp_t *c) {
            return call(c, credits.unblank) ? refresh_page(c) : 1; // TODO(waits): direct display_unblank.
        }}, {credits.refresh, refresh_page}, {credits.begin, [](gsp_t *c) {
            c->r[A11] = 4 * eq::display::TSEC;
            return sleep(c, credits.sleep, 1, credits.tick);
        }}, {credits.tick, wait_input<false>}, {credits.extra_tick, wait_input<true>}, {credits.restart, restart_attract}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : entries) {
        if (!gsp_native_register(addr, 1, fn, "credits screen")) {
            error = "cannot register credits screen";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

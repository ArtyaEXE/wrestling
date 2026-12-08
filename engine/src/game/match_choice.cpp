// PROGRESS.ASM: resolve the two players' independent choices of match mode.
#include "game/mproc.h"
#include "game/select_navigation.h"
#include "game/match_flow.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
struct { uint32_t confirmed[2], sleep, flash, wake; } choice;
native::Probe update("get ready: 2 player question: a tick");

int finish_choice(gsp_t *c)
{
    c->r[A9] = c->r[A9] == 3;
    if (!translated_modules()) {
        c->r[A7] = choice.flash;
        return finish_match_choice(c);
    }
    c->r[A10] = rd_long(c, c->r[A12]);
    c->r[A8] = rd_long(c, c->r[A12] + 32);
    GSP_NZ(c, c->r[A8]);
    c->v = 0;
    const auto parent = rd_long(c, c->r[A12] + 64);
    c->r[A12] += 96;
    c->r[A7] = choice.flash;
    return return_from_independent_choice(c, parent);
}

int show_choices(gsp_t *c)
{
    const auto confirmed = rd_word(c, choice.confirmed[0]) | (rd_word(c, choice.confirmed[1]) << 1);
    if (confirmed == 3 || (confirmed & ~c->r[A9] & 3u)) return finish_choice(c);
    native::hit(update);
    if (!display_independent_choices(c)) return 1;
    return sleep(c, choice.sleep, 1, choice.wake);
}

int poll_choices(gsp_t *c)
{
    if (!translated_modules() && !resume_match_choice(c)) return invalid_presentation(c);
    bool second_stick = false;
    for (unsigned player = 0; player < 2; ++player) {
        if (rd_word(c, choice.confirmed[player])) continue;
        c->r[A0] = player;
        get_but_val_cur(c);
        const uint32_t pressed = c->r[A0] != 0;
        wr_word(c, choice.confirmed[player], pressed);
        const auto saved_a10 = c->r[A10], countdown = c->r[A11];
        if (!call_cpp<create_process>(c, {{A0, pressed}, {A1, 0}, {A7, choice.flash}, {A10, pressed}, {A11, player}}, 3)) return 1;
        c->r[A10] = saved_a10;
        c->r[A11] = countdown;
        c->r[A0] = player;
        get_stick_val_cur(c);
        const auto stick = c->r[A0], mask = 1u << player;
        if (stick & 1u) c->r[A9] &= ~mask;
        else if (stick & 2u) c->r[A9] |= mask;
        if (player == 1) second_stick = stick != 0;
    }
    if (!wait_for_mode_confirmation && !second_stick && !--c->r[A11]) return finish_choice(c);
    return show_choices(c);
}
} // namespace

int start_independent_choice(gsp_t *c)
{
    if (translated_modules()) {
        save_process_word(c, c->r[A8]);
        save_process_word(c, c->r[A10]);
    }
    c->r[A9] = 0;
    for (auto addr : choice.confirmed) wr_word(c, addr, 0);
    c->r[A11] = 5 * eq::display::TSEC;
    return show_choices(c);
}

bool register_match_choice(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_lists(s);
    choice = {{s("p1sel"), s("p2sel")}, s("PRCSLP"), s("flash_pcurs"), s("PROGRESS::__blk462.do_hi.wake")};
    const auto entry = s("ind_select");
    if (!error.empty()) return false;
    if (!register_native_entry(entry, [](gsp_t *c) {
            if (!translated_modules() && !restore_match_choice_entry(c)) return invalid_presentation(c);
            return start_independent_choice(c);
        }, "ind_select") ||
        !register_native_entry(choice.wake, poll_choices, "ind_select: read choices")) {
        error = "cannot register independent match selection";
        return false;
    }
    return true;
}
} // namespace wwf::game

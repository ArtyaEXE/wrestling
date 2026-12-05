// Preserve the register and sound-port observations of the original button wait.
#include "game/button_wait.h"
#include "game/cmos.h"
#include "game/held_controls.h"
#include "game/high_scores.h"
#include "game/match_title.h"
#include "game/sound_effects.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
bool resume_dcs_logo(gsp_t *c, uint32_t parent);
namespace {
struct { uint32_t entry, wake, suppression, saved, after, sleep; } button_wait;
native::Probe polling("wait_on_butn: a tick"), button("wait_on_butn: pressed"),
              fallback("wait_on_butn: invalid volume"), timeout("wait_on_butn: timed out");

int wait_for_button(gsp_t *c)
{
    native::hit(polling);
    return sleep(c, button_wait.sleep, 1, button_wait.wake);
}

int check_button(gsp_t *c)
{
    poll_held_controls(c);
    if (c->z) {
        if (--c->r[A10]) return wait_for_button(c);
        native::hit(timeout);
    } else {
        native::hit(button);
        wr_word(c, button_wait.saved, rd_word(c, button_wait.suppression));
        wr_word(c, button_wait.suppression, 0);
        c->r[A0] = eq::audit::ADJVOLUME;
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
        if (!call_cpp<read_adjustment>(c)) return 1;
        auto volume = c->r[A0];
        gsp_sub(c, volume, 0, 0);
        if (!(c->n ^ c->v)) gsp_sub(c, volume, 255, 0);
        if (volume > 255) {
            native::hit(fallback);
            c->r[A0] = 28;
            GSP_NZ(c, c->r[A0]);
            c->v = 0;
        }
        if (!call_cpp<set_master_volume>(c)) return 1;
        c->r[A0] = 0xb6;
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
        if (!call_cpp<play_sound_effect>(c)) return 1;
        c->r[A0] = rd_word(c, button_wait.saved);
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
        wr_word(c, button_wait.suppression, c->r[A0]);
    }
    const auto parent = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = button_wait.after; // RETP leaves the following instruction in A7.
    if (!resume_dcs_logo(c, parent) && !resume_score_button_wait(c, parent) &&
        !resume_round_button_wait(c, parent) && !resume_match_button_wait(c, parent)) c->pc = parent;
    return 1;
}

} // namespace

int start_attract_button_wait(gsp_t *c, uint32_t parent, uint32_t ticks)
{
    c->r[A10] = ticks;
    push_process_return(c, parent);
    return wait_for_button(c);
}

int start_attract_button_wait(gsp_t *c, ButtonWaitExit exit, uint32_t ticks)
{
    return start_attract_button_wait(c, legacy_button_wait_return(exit), ticks);
}

void bind_button_wait(const Symbols &s)
{
    button_wait = {s("wait_on_butn"), s("ATTRACT::__blk215.lp.wake"), s("SOUNDSUP"), s("TEMP"),
                   s("DCS_LOGO"), s("PRCSLP")};
}

bool register_button_wait(const Symbols &s)
{
    bind_button_wait(s);
    if (!s.error.empty()) return false;
    if (!register_native_entry(button_wait.entry, wait_for_button, "attract screen process") ||
        !register_native_entry(button_wait.wake, check_button, "attract screen process")) {
        s.error = "cannot register button wait";
        return false;
    }
    return true;
}
} // namespace wwf::game

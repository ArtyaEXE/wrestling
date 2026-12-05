#include "game/button_wait.h"
#include "game/audio_state.h"
#include "game/cmos.h"
#include "game/dcs_logo_state.h"
#include "game/held_controls.h"
#include "game/high_scores.h"
#include "game/match_title.h"
#include "game/mproc.h"
#include "game/sound_effects.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t entry, wake, suppression, saved, after, sleeper;
} wait;
native::Probe polling("wait_on_butn: a tick"), button("wait_on_butn: pressed"),
              fallback("wait_on_butn: invalid volume"), timeout("wait_on_butn: timed out"),
              continued("wait_on_butn: typed return");

enum class PollResult { pending, pressed, timed_out };

PollResult poll_button(uint32_t &remaining, bool held)
{
    if (held) return PollResult::pressed;
    // A zero starting count wraps as it did under DSJ.
    return --remaining ? PollResult::pending : PollResult::timed_out;
}

int delay(gsp_t *c, const ProcessLocals &locals)
{
    native::hit(polling);
    return sleep_task(c, wait.sleeper, 1, wait.wake, locals);
}

bool acknowledge_button(gsp_t *c)
{
    native::hit(button);
    constexpr auto mute = &audio::Commentary::suppressed;
    const auto suppressed = read_audio_word(c, wait.suppression, mute);
    wr_word(c, wait.saved, suppressed);
    write_audio_word(c, wait.suppression, mute, 0);
    auto volume = cabinet_adjustment(c, eq::audit::ADJVOLUME);
    if (volume > 255) {
        native::hit(fallback);
        volume = 28;
    }
    const bool played = apply_master_volume(c, volume) && play_task_sound(c, 0xb6);
    write_audio_word(c, wait.suppression, mute, suppressed);
    c->r[A0] = suppressed;
    set_result_flags(c, suppressed);
    return played;
}

int finish_wait_destination(gsp_t *c, ButtonWaitExit exit)
{
    switch (exit) {
    case ButtonWaitExit::dcs: return finish_dcs_button_wait(c);
    case ButtonWaitExit::round: return finish_round_button_wait(c);
    case ButtonWaitExit::match: return finish_match_button_wait(c);
    case ButtonWaitExit::score_intercontinental:
    case ButtonWaitExit::score_world:
    case ButtonWaitExit::score_tag:
    case ButtonWaitExit::score_pin:
    case ButtonWaitExit::score_streak:
        return finish_score_button_wait(c, exit);
    default: break;
    }
    if (c->trace || c->block_profile) {
        c->pc = legacy_button_wait_return(exit);
        return 1;
    }
    if (exit == ButtonWaitExit::bio || exit == ButtonWaitExit::hints) return finish_bio_button_wait(c, exit);
    return finish_attract_screen_button_wait(c, exit);
}

int finish(gsp_t *c, const ProcessLocals &locals)
{
    publish_process_locals(c, locals);
    c->r[A7] = wait.after;
    if (const auto exit = end_button_wait(c)) {
        native::hit(continued);
        finish_wait_destination(c, *exit);
        return 1;
    }
    if (c->running_slice == GSP_DIRECT_TASK) return invalid_presentation(c);
    // The numeric wait entry is still callable by the reference and diagnostic fixtures.
    c->pc = restore_process_word(c);
    return 1;
}

int wait_entry(gsp_t *c)
{
    return delay(c, current_process_locals(c));
}

int check_button(gsp_t *c)
{
    auto locals = read_process_task(c).locals;
    switch (poll_button(locals.a10, poll_held_controls(c) != 0)) {
    case PollResult::pending: return delay(c, locals);
    case PollResult::pressed: return acknowledge_button(c) ? finish(c, locals) : 1;
    case PollResult::timed_out:
        native::hit(timeout);
        return finish(c, locals);
    }
    return 1;
}
} // namespace

int start_attract_button_wait(gsp_t *c, uint32_t parent, uint32_t ticks)
{
    push_process_return(c, parent);
    auto locals = current_process_locals(c);
    locals.a10 = ticks;
    const auto *entry = find_native_entry(wait.entry);
    if (entry && entry->fn == wait_entry && !c->trace && !c->block_profile) return delay(c, locals);
    publish_process_locals(c, locals);
    c->pc = wait.entry;
    return 1;
}

int start_attract_button_wait(gsp_t *c, ButtonWaitExit exit, uint32_t ticks)
{
    const auto *entry = find_native_entry(wait.entry);
    if (!entry || entry->fn != wait_entry || c->trace || c->block_profile)
        return start_attract_button_wait(c, legacy_button_wait_return(exit), ticks);
    if (!begin_button_wait(c, exit)) return invalid_presentation(c);
    auto locals = current_process_locals(c);
    locals.a10 = ticks;
    return delay(c, locals);
}

void bind_button_wait(const Symbols &s)
{
    wait = {s("wait_on_butn"), s("ATTRACT::__blk215.lp.wake"), s("SOUNDSUP"), s("TEMP"),
            s("DCS_LOGO"), s("PRCSLP")};
}

bool register_button_wait(const Symbols &s)
{
    bind_button_wait(s);
    if (!s.error.empty()) return false;
    if (!register_native_entry(wait.entry, wait_entry, "attract screen process") ||
        !register_native_entry(wait.wake, check_button, "attract screen process")) {
        s.error = "cannot register button wait";
        return false;
    }
    return true;
}
} // namespace wwf::game

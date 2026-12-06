// UTIL.ASM: WIPEOUT runs across two changes of dirqtimer. dirq_wait services the normal frame boundary.
#include "game/match_setup.h"
#include "game/audio_state.h"
#include "game/match_flow.h"
#include "game/palette.h"
#include "game/screen_wipe.h"
#include "game/display.h"
#include "game/dirq.h"
#include "game/mproc.h"
#include "game/processor_state.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
native::Probe screen_resume("frame: resumed screen after display tick");
native::Probe restored_queue("frame: restored process queue during screen wait");

struct Return { uint32_t pc, entry; gsp_native_fn fn; };
std::array<Return,static_cast<unsigned>(WipeCaller::count)> callers{};
struct {
    uint32_t first, last, wait, clear_bits, speed, sound, syscopy, endless;
    std::array<uint32_t,6> clear;
} wipe;
struct { uint32_t start, parent, pregame, pregame_parent, clear_return; } match_wipe;

uint32_t begin_display_wait(gsp_t *c)
{
    const auto timer = read_frame_word(c, FrameWord::elapsed);
    c->r[A0] = timer;
    set_program_counter(c, wipe.wait);
    return timer;
}

int wait_for_legacy_display(gsp_t *c, uint32_t return_pc)
{
    push_word(c, return_pc);
    park_display_wait(c, begin_display_wait(c));
    return 1;
}

bool clear_world(gsp_t *c)
{
    for (auto address : wipe.clear) wr_word(c, address, 0);
    write_audio_word(c, wipe.endless, &audio::Commentary::looping_channel, 0);
    wr_word(c, wipe.speed, eq::display::OWSPD);
    if (!call_cpp<remove_masked_processes>(c, {{A0, 0}, {A1, 0}})) return false;
    { Frame frame(c); clear_background_bits(c, wipe.clear_bits); }
    disable_page_flip(c);
    write_audio_word(c, wipe.sound, &audio::Commentary::suppressed, 0);
    write_frame_word(c, FrameWord::sky, 0);
    const auto enabled = c->st_rest & GSP_ST_IE;
    c->st_rest &= ~GSP_ST_IE;
    const auto control = rd_word(c, wipe.syscopy) | eq::sys::SYSCINIT;
    wr_word(c, wipe.syscopy, control);
    wr_word(c, eq::sys::SYSCTRL, control);
    c->st_rest |= enabled;
    return true;
}

bool reset_display(gsp_t *c)
{
    { Frame frame(c); initialize_game_display(c); }
    const auto saved_status = status(c);
    set_status(c, saved_status & ~GSP_ST_IE);
    reset_game_palettes(c);
    set_status(c, saved_status);
    return clear_world(c);
}

ScreenTransition transition_at(WipeCaller caller, WipeStage stage, uint32_t slot)
{
    const auto parent = caller == WipeCaller::match ? match_wipe.parent : caller == WipeCaller::pregame ?
                        match_wipe.pregame_parent : callers[static_cast<unsigned>(caller)].pc;
    if (stage == WipeStage::special_return)
        return {caller, stage, slot, {wipe.last, match_wipe.clear_return, parent}};
    return {caller, stage, slot, {stage == WipeStage::before_reset ? wipe.first : wipe.last, parent, 0}};
}

void write_original_returns(gsp_t *c, const ScreenTransition &transition, unsigned first = 0)
{
    for (unsigned i = first; i < transition.return_words(); ++i)
        wr_long(c, transition.wait_slot + 32 * i, transition.original_returns[i]);
}

int wait_for_screen_phase(gsp_t *c, const ScreenTransition &transition)
{
    // Legacy services still see the same stack depth during the display interrupt.
    set_stack_pointer(c, transition.wait_slot);
    if (park_display_wait(c, begin_display_wait(c))) {
        auto &frame = machine::machine_of(c)->process_frame;
        frame.transition = transition;
    } else {
        write_original_returns(c, transition);
    }
    return 1;
}

void bind_wipe(const Symbols &s)
{
    bind_display_dma(s);
    bind_palette_allocation(s);
    bind_process_lists(s);
    wipe = {s("UTIL::WIPEOUT.after_dirq_wait"), s("UTIL::WIPEOUT2.after_dirq_wait"), s("dirqwlp"),
            s("BAKBITS"), s("WSPEED"), s("SOUNDSUP"), s("SYSCOPY"), s("ENDLESS_SOUND"),
            {s("gndstat"), s("dtype"), s("are_we_waiting_f"), s("IGNORE_CHAR_WIDTH"),
             s("debris_count"), s("WFLG")}};
}
} // namespace

bool park_display_wait(gsp_t *c, uint32_t previous_timer)
{
    auto &frame = machine::machine_of(c)->process_frame;
    if (frame.phase == ProcessFrame::disabled || c->running_slice == GSP_SYNC_CALL || c->stop || c->budget <= 0 ||
        c->trace || c->block_profile || gsp_irq_ready(c)) return false;

    frame.display_timer = previous_timer;
    c->r[A0] = c->r[A1] = previous_timer;
    gsp_sub(c, previous_timer, previous_timer, 0);
    set_program_counter(c, wipe.wait);
    c->budget = 0;
    return true;
}

void resume_display_wait(gsp_t *c, uint32_t previous_timer)
{
    c->hist[c->hist_pos++ & 63] = wipe.wait;
    const auto current = read_frame_word(c, FrameWord::elapsed);
    c->r[A1] = current;
    gsp_sub(c, current, previous_timer, 0);
    if (current == previous_timer) {
        if (!park_display_wait(c, previous_timer)) release_screen_wait_to_cpu(c);
        return;
    }
    native::hit(screen_resume);
    if (!resume_screen_wipe(c)) returns(c);
    continue_after_task_yield(c);
}

void release_screen_wait_to_cpu(gsp_t *c)
{
    auto &transition = machine::machine_of(c)->process_frame.transition;
    if (!transition) return;
    write_original_returns(c, *transition);
    transition.reset();
}

void bind_screen_wipe(const Symbols &s, WipeCaller caller, const char *entry, const char *return_symbol, gsp_native_fn resume)
{
    bind_wipe(s);
    match_wipe.clear_return = s("UTIL::SPECIAL_WIPEOUT.after_wipeout2");
    callers[static_cast<unsigned>(caller)] = {s(return_symbol), s(entry), resume};
}

void bind_match_wipe(const Symbols &s)
{
    match_wipe = {s("start_match"), s("WRESTLE::start_match.after_special_wipeout"),
                  s("pregame_show"),s("SELECT::__blk361#belt_is_set.after_special_wipeout"),
                  s("UTIL::SPECIAL_WIPEOUT.after_wipeout2")};
}

int begin_match_wipe(gsp_t *c,bool pregame)
{
    return begin_special_wipe(c, pregame ? WipeCaller::pregame : WipeCaller::match);
}

int begin_screen_wipe(gsp_t *c, WipeCaller caller)
{
    return wait_for_screen_phase(c, transition_at(caller, WipeStage::before_reset, stack_pointer(c) - 64));
}

int begin_special_wipe(gsp_t *c, WipeCaller caller)
{
    const auto transition = transition_at(caller, WipeStage::special_return, stack_pointer(c) - 96);
    set_stack_pointer(c, transition.wait_slot + 32);
    if (!clear_world(c)) {
        write_original_returns(c, transition, 1);
        return 1;
    }
    return wait_for_screen_phase(c, transition);
}

namespace {
std::optional<ScreenTransition> read_saved_transition(gsp_t *c)
{
    const auto sp = stack_pointer(c);
    if (!wipe.first || (sp & 31) || sp < machine::kRamBase || sp > machine::kRamEnd - 64) return {};
    const auto phase = rd_long(c, sp);
    if (phase != wipe.first && phase != wipe.last) return {};
    auto parent = rd_long(c, sp + 32);
    auto stage = phase == wipe.first ? WipeStage::before_reset : WipeStage::before_return;
    if (phase == wipe.last && parent == match_wipe.clear_return) {
        if (sp > machine::kRamEnd - 96) return {};
        stage = WipeStage::special_return;
        parent = rd_long(c, sp + 64);
        if (parent == match_wipe.pregame_parent && find_native(match_wipe.pregame))
            return transition_at(WipeCaller::pregame, stage, sp);
        if (parent == match_wipe.parent && find_native(match_wipe.start))
            return transition_at(WipeCaller::match, stage, sp);
    }
    for (unsigned i = 0; i < callers.size(); ++i) {
        const auto &caller = callers[i];
        if (caller.pc == parent && caller.fn && find_native(caller.entry))
            return transition_at(static_cast<WipeCaller>(i), stage, sp);
    }
    return {};
}
} // namespace

void restore_screen_transition(gsp_t *c)
{
    auto &frame = machine::machine_of(c)->process_frame;
    frame.transition = read_saved_transition(c);
    if (!frame.transition) return;

    // The wipe holds two return words, or three for SPECIAL_WIPEOUT. Only recover
    // ownership when the original process-dispatch return is immediately below them.
    const auto &transition = *frame.transition;
    const auto queue_slot = transition.wait_slot + 32 * transition.return_words();
    if (queue_slot > machine::kRamEnd - 32 || rd_long(c, queue_slot) != frame.legacy_return) return;
    frame.return_slot = queue_slot;
    frame.phase = ProcessFrame::dispatching;
    native::hit(restored_queue);
}

bool resume_screen_wipe(gsp_t *c)
{
    auto &frame = machine::machine_of(c)->process_frame;
    auto transition = frame.transition;
    frame.transition.reset();
    if (!transition || transition->wait_slot != stack_pointer(c)) transition = read_saved_transition(c);
    if (!transition) return false;

    const auto caller = transition->caller;
    const auto stage = transition->stage;
    const auto slot = transition->wait_slot;
    if (stage == WipeStage::before_reset) {
        set_stack_pointer(c, slot + 32);
        if (reset_display(c)) wait_for_screen_phase(c, transition_at(caller, WipeStage::before_return, slot));
        else write_original_returns(c, *transition, 1);
        return true;
    }
    set_stack_pointer(c, slot + 64);
    if (stage == WipeStage::special_return) initialize_game_display(c, DisplayPixels::preserve);
    set_stack_pointer(c, slot + 32 * transition->return_words());
    if (caller == WipeCaller::pregame) finish_pregame_wipe(c);
    else if (caller == WipeCaller::match) finish_match_wipe(c);
    else callers[static_cast<unsigned>(caller)].fn(c);
    return true;
}

// UTIL.ASM WIPEOUT / WIPEOUT2 / SPECIAL_WIPEOUT for the original's other callers: the same steps as above, the
// display waits in dirq_wait; where it comes back (the after_dirq_wait returns) the wipe goes on here.
bool register_screen_wipe(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_wipe(s);
    const auto entry = s("WIPEOUT"), entry2 = s("WIPEOUT2"), special = s("SPECIAL_WIPEOUT"),
               special_back = s("UTIL::SPECIAL_WIPEOUT.after_wipeout2");
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {entry, [](gsp_t *c) { return wait_for_legacy_display(c, wipe.first); }},
        {wipe.first, [](gsp_t *c) {
             if (reset_display(c)) return wait_for_legacy_display(c, wipe.last);
             return 1;
         }},
        {entry2, [](gsp_t *c) {
             if (clear_world(c)) return wait_for_legacy_display(c, wipe.last);
             return 1;
         }},
        {wipe.last, returns},
        {special, [](gsp_t *c) {
             push_word(c, match_wipe.clear_return);
             if (clear_world(c)) return wait_for_legacy_display(c, wipe.last);
             return 1;
         }},
        {special_back, [](gsp_t *c) {
             initialize_game_display(c, DisplayPixels::preserve);
             return returns(c);
         }},
    };
    match_wipe.clear_return = special_back;
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!register_native_entry(address, fn, "WIPEOUT")) {
            error = "cannot register WIPEOUT";
            return false;
        }
    return true;
}
} // namespace wwf::game

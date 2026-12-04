// UTIL.ASM: WIPEOUT runs across two changes of dirqtimer. dirq_wait services the normal frame boundary.
#include "game/match_setup.h"
#include "game/match_flow.h"
#include "game/palette.h"
#include "game/screen_wipe.h"
#include "game/display.h"
#include "game/mproc.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
namespace {
native::Probe screen_resume("frame: resumed screen after display tick");
native::Probe restored_queue("frame: restored process queue during screen wait");

struct Return { uint32_t pc, entry; gsp_native_fn fn; };
std::array<Return,static_cast<unsigned>(WipeCaller::count)> callers{};
struct {
    uint32_t first, last, timer, wait, clear_bits, flip, page, speed, sound, sky, syscopy;
    std::array<uint32_t,7> clear;
} wipe;
struct { uint32_t start, parent, pregame, pregame_parent, clear_return; } match_wipe;

int wait_for_display(gsp_t *c, uint32_t return_pc)
{
    gsp_push(c, return_pc);
    c->r[A0] = rd_word(c, wipe.timer);
    c->pc = wipe.wait;
    park_display_wait(c);
    return 1;
}

void clear_world(gsp_t *c)
{
    for (auto address : wipe.clear) wr_word(c, address, 0);
    wr_word(c, wipe.speed, eq::display::OWSPD);
    if (!call_cpp<remove_masked_processes>(c, {{A0, 0}, {A1, 0}})) return;
    { Frame frame(c); clear_background_bits(c, wipe.clear_bits); }
    disable_page_flip(c, wipe.flip, wipe.page);
    wr_word(c, wipe.sound, 0);
    wr_word(c, wipe.sky, 0);
    const auto enabled = c->st_rest & GSP_ST_IE;
    c->st_rest &= ~GSP_ST_IE;
    const auto control = rd_word(c, wipe.syscopy) | eq::sys::SYSCINIT;
    wr_word(c, wipe.syscopy, control);
    wr_word(c, eq::sys::SYSCTRL, control);
    c->st_rest |= enabled;
    wait_for_display(c, wipe.last);
}

void reset_display(gsp_t *c)
{
    { Frame frame(c); initialize_game_display(c); }
    gsp_push(c, gsp_get_st(c));
    c->st_rest &= ~GSP_ST_IE;
    if (!call_cpp<init_palettes>(c)) return;
    gsp_set_st(c, gsp_pop(c));
    clear_world(c);
}
void remember_transition(gsp_t *c, WipeCaller caller, WipeStage stage, uint32_t wait_slot)
{
    auto &frame = machine::machine_of(c)->process_frame;
    if (frame.phase != ProcessFrame::disabled && !c->trace && !c->block_profile)
        frame.transition = ScreenTransition{caller, stage, wait_slot};
}

void bind_wipe(const Symbols &s)
{
    bind_display_dma(s);
    bind_palette_allocation(s);
    bind_process_lists(s);
    wipe = {s("UTIL::WIPEOUT.after_dirq_wait"), s("UTIL::WIPEOUT2.after_dirq_wait"), s("dirqtimer"), s("dirqwlp"),
            s("BAKBITS"), s("dpageflip"), s("dpage"), s("WSPEED"),
            s("SOUNDSUP"), s("IRQSKYE"), s("SYSCOPY"),
            {s("gndstat"), s("dtype"), s("are_we_waiting_f"), s("IGNORE_CHAR_WIDTH"), s("ENDLESS_SOUND"),
             s("debris_count"), s("WFLG")}};
}
} // namespace

bool park_display_wait(gsp_t *c)
{
    auto &frame = machine::machine_of(c)->process_frame;
    if (frame.phase == ProcessFrame::disabled || c->running_slice == GSP_SYNC_CALL || c->stop || c->budget <= 0 ||
        c->trace || c->block_profile || gsp_irq_ready(c)) return false;

    frame.display_timer = c->r[A0];
    c->r[A1] = c->r[A0];
    gsp_sub(c, c->r[A1], c->r[A0], 0);
    gsp_wait_for_interrupt(c, wipe.wait);
    return true;
}

void resume_display_wait(gsp_t *c, uint32_t previous_timer)
{
    c->hist[c->hist_pos++ & 63] = wipe.wait;
    c->r[A1] = rd_word(c, wipe.timer);
    gsp_sub(c, c->r[A1], previous_timer, 0);
    if (c->z) {
        park_display_wait(c);
        return;
    }
    native::hit(screen_resume);
    if (!resume_screen_wipe(c)) returns(c);
    continue_after_task_yield(c);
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
    remember_transition(c, pregame ? WipeCaller::pregame : WipeCaller::match, WipeStage::special_return, c->r[SP] - 96);
    gsp_push(c,pregame ? match_wipe.pregame_parent : match_wipe.parent);
    gsp_push(c,match_wipe.clear_return);
    clear_world(c);
    return 1;
}

int begin_screen_wipe(gsp_t *c, WipeCaller caller)
{
    remember_transition(c, caller, WipeStage::before_reset, c->r[SP] - 64);
    gsp_push(c, callers[static_cast<unsigned>(caller)].pc);
    return wait_for_display(c, wipe.first);
}

int begin_special_wipe(gsp_t *c, WipeCaller caller)
{
    remember_transition(c, caller, WipeStage::special_return, c->r[SP] - 96);
    gsp_push(c, callers[static_cast<unsigned>(caller)].pc);
    gsp_push(c, match_wipe.clear_return);
    clear_world(c);
    return 1;
}

namespace {
std::optional<ScreenTransition> read_saved_transition(gsp_t *c)
{
    const auto sp = c->r[SP];
    if (!wipe.first || (sp & 31) || sp < machine::kRamBase || sp > machine::kRamEnd - 64) return {};
    const auto phase = rd_long(c, sp);
    if (phase != wipe.first && phase != wipe.last) return {};
    auto parent = rd_long(c, sp + 32);
    auto stage = phase == wipe.first ? WipeStage::before_reset : WipeStage::before_return;
    if (phase == wipe.last && parent == match_wipe.clear_return) {
        if (sp > machine::kRamEnd - 96) return {};
        stage = WipeStage::special_return;
        parent = rd_long(c, sp + 64);
        if (parent == match_wipe.pregame_parent && gsp_native_find(match_wipe.pregame))
            return ScreenTransition{WipeCaller::pregame, stage, sp};
        if (parent == match_wipe.parent && gsp_native_find(match_wipe.start))
            return ScreenTransition{WipeCaller::match, stage, sp};
    }
    for (unsigned i = 0; i < callers.size(); ++i) {
        const auto &caller = callers[i];
        if (caller.pc == parent && caller.fn && gsp_native_find(caller.entry))
            return ScreenTransition{static_cast<WipeCaller>(i), stage, sp};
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
    const auto queue_slot = transition.wait_slot + (transition.stage == WipeStage::special_return ? 96 : 64);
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
    if (!transition || transition->wait_slot != c->r[SP]) transition = read_saved_transition(c);
    if (!transition) return false;

    const auto [caller, stage, slot] = *transition;
    c->r[SP] += 32;
    if (stage == WipeStage::before_reset) {
        remember_transition(c, caller, WipeStage::before_return, slot);
        reset_display(c);
        return true;
    }
    c->r[SP] += 32;
    if (stage == WipeStage::special_return) {
        initialize_game_display(c, DisplayPixels::preserve);
        c->r[SP] += 32;
    }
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
        {entry, [](gsp_t *c) { return wait_for_display(c, wipe.first); }},
        {wipe.first, [](gsp_t *c) {
             reset_display(c);
             return 1;
         }},
        {entry2, [](gsp_t *c) {
             clear_world(c);
             return 1;
         }},
        {wipe.last, returns},
        {special, [](gsp_t *c) {
             gsp_push(c, match_wipe.clear_return);
             clear_world(c);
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
        if (!gsp_native_register_entry(address, fn, "WIPEOUT")) {
            error = "cannot register WIPEOUT";
            return false;
        }
    return true;
}
} // namespace wwf::game

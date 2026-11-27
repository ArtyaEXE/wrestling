// UTIL.ASM: WIPEOUT runs across two changes of dirqtimer. dirq_wait services the normal frame boundary.
#include "game/palette.h"
#include "game/screen_wipe.h"
#include "game/display.h"
#include "game/mproc.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
namespace {
struct Return { uint32_t pc, entry; gsp_native_fn fn; };
std::array<Return,static_cast<unsigned>(WipeCaller::count)> callers{};
struct {
    uint32_t first, last, timer, wait, display_init, clear_bits, flip, page, speed, sound, sky, syscopy;
    std::array<uint32_t,7> clear;
} wipe;

int wait_for_display(gsp_t *c, uint32_t return_pc)
{
    gsp_push(c, return_pc);
    c->r[A0] = rd_word(c, wipe.timer);
    c->pc = wipe.wait;
    return 1;
}

void reset_display(gsp_t *c)
{
    if (!call(c, wipe.display_init)) return; // TODO(waits): direct display_init.
    gsp_push(c, gsp_get_st(c));
    c->st_rest &= ~GSP_ST_IE;
    if (!call_cpp<init_palettes>(c)) return;
    gsp_set_st(c, gsp_pop(c));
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
} // namespace

void bind_screen_wipe(const Symbols &s, WipeCaller caller, const char *entry, const char *return_symbol, gsp_native_fn resume)
{
    bind_palette_allocation(s);
    bind_process_lists(s);
    wipe = {s("UTIL::WIPEOUT.after_dirq_wait"), s("UTIL::WIPEOUT2.after_dirq_wait"), s("dirqtimer"), s("dirqwlp"),
            s("display_init"), s("BAKBITS"), s("dpageflip"), s("dpage"), s("WSPEED"),
            s("SOUNDSUP"), s("IRQSKYE"), s("SYSCOPY"),
            {s("gndstat"), s("dtype"), s("are_we_waiting_f"), s("IGNORE_CHAR_WIDTH"), s("ENDLESS_SOUND"),
             s("debris_count"), s("WFLG")}};
    callers[static_cast<unsigned>(caller)] = {s(return_symbol), s(entry), resume};
}

int begin_screen_wipe(gsp_t *c, WipeCaller caller)
{
    gsp_push(c, callers[static_cast<unsigned>(caller)].pc);
    return wait_for_display(c, wipe.first);
}

bool resume_screen_wipe(gsp_t *c)
{
    if (!wipe.first) return false;
    const auto phase = rd_long(c, c->r[SP]);
    if (phase != wipe.first && phase != wipe.last) return false;
    const auto parent = rd_long(c, c->r[SP] + 32);
    for (const auto &caller : callers) {
        if (caller.pc != parent || !caller.fn || !gsp_native_find(caller.entry)) continue;
        gsp_pop(c); // dirq_wait returned after the actual display interrupt.
        if (phase == wipe.first) reset_display(c);
        else {
            gsp_pop(c); // WIPEOUT's caller is resumed directly at its own stack depth.
            caller.fn(c);
        }
        return true;
    }
    return false;
}
} // namespace wwf::game

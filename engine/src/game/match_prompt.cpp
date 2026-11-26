// PROGRESS.ASM: the pre-match title and play-mode prompts.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t objects, palette, sleep, top_plate, white_plate, yellow_text, white_text;
    uint32_t cursors, sound, suicide, palette_cycle;
    uint32_t world_y, background_update, highlight, question_type, ind_select, buttons, sticks;
} prompt;
uint32_t text_dim, text_next, after_flash_return;
native::Probe highlighted("hilight: choice"), blink("flash_it: a flash");

// The original saves A0, A9, A10 and A11 before calling the palette allocator.
bool highlight_prompt(gsp_t *c)
{
    native::hit(highlighted);
    const auto choice = c->r[A9], saved_a0 = c->r[A0];
    for (unsigned slot = 0; slot < 8; ++slot) {
        const auto object = rd_long(c, prompt.objects + 32 * slot);
        const auto control = rd_word(c, object + eq::display::OCTRL);
        const bool middle = slot >= 2 && slot < 6;
        c->r[A14] = middle == (choice != 0) ? control | 2u : control & ~2u;
        wr_word(c, object + eq::display::OCTRL, c->r[A14]);
    }
    for (unsigned index = 0; index < 4; ++index) {
        const bool selected = (choice == 0) == (index < 2);
        const auto palette = (index & 1) ? (selected ? prompt.yellow_text : prompt.white_text)
                                         : (selected ? prompt.top_plate : prompt.white_plate);
        if (!call(c, prompt.palette, {{A0, palette}}, 5)) return false; // TODO(pal): call -> C++
        const auto object = rd_long(c, prompt.objects + 32 * (8 + index));
        wr_word(c, object + eq::display::OPAL, c->r[A0]);
        GSP_NZ(c, object);
        c->v = 0;
    }
    c->r[A0] = saved_a0;
    return true;
}

template<bool Bright>
int flash_phase(gsp_t *c)
{
    if constexpr (Bright) native::hit(blink);
    const auto address = c->r[A8] + eq::display::OCTRL;
    const auto control = rd_word(c, address);
    c->n = control >> 31;
    c->v = 0;
    c->r[A9] = Bright ? (control | 8u) & ~2u : (control & ~8u) | 2u;
    c->z = c->r[A9] == 0;
    gsp_st(c, address, 0, c->r[A9]);
    return sleep(c, prompt.sleep, 3, Bright ? text_dim : text_next);
}

int start_flash(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = gsp_add(c, prompt.objects, (r[A9] ? 10u : 8u) * 32, 0);
    r[A12] -= c->fs[1];
    gsp_st(c, r[A12], 1, r[A9]);
    r[A8] = gsp_ld(c, r[A10], 1);
    r[A9] = 0x1f1f;
    gsp_st(c, r[A8] + eq::display::OCONST, 0, r[A9]);
    r[A11] = 3;
    return flash_phase<true>(c);
}

int finish_flash(gsp_t *c)
{
    if (--c->r[A11]) return flash_phase<true>(c);
    c->r[A9] = rd_long(c, c->r[A12]);
    GSP_NZ(c, c->r[A9]);
    c->v = 0;
    c->r[A12] += c->fs[1];
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = after_flash_return;
    return 1;
}
uint32_t cursor_dim, cursor_next;
native::Probe cursorMoved("set_pcurs_pos: changed row"), cursorSkipped("flash_pcurs: nothing picked"),
              cursorBlink("flash_pcurs: a flash");

bool position_cursors(gsp_t *c)
{
    c->r[A8] = prompt.cursors;
    for (unsigned player = 0; player < 2; ++player) {
        const auto cursor = rd_long(c, c->r[A8]);
        c->r[A8] += 32;
        const uint32_t row = (c->r[A9] & (1u << player)) ? 440 : 349;
        c->r[A2] = rd_word(c, cursor + eq::display::OYPOS);
        if (c->r[A2] != row) {
            native::hit(cursorMoved);
            if (!call(c, prompt.sound, {{A0, 0xc7}}, 3)) return false;
        }
        wr_word(c, cursor + eq::display::OYPOS, row);
        c->r[A0] = rd_long(c, c->r[A8]);
        c->r[A8] += 32;
        c->r[A1] = gsp_sub(c, row, 8, 0);
        wr_word(c, c->r[A0] + eq::display::OYPOS, c->r[A1]);
    }
    return true;
}

template<bool Bright>
int cursor_phase(gsp_t *c)
{
    const auto address = c->r[A9] + eq::display::OCTRL;
    if constexpr (Bright) {
        native::hit(cursorBlink);
        const auto control = rd_word(c, address);
        c->n = control >> 31;
        c->v = 0;
        c->r[A8] = (control | 8u) & ~2u;
    } else {
        // The dim phase uses the value saved before sleep, even if the object changed.
        c->r[A8] = (c->r[A8] & ~8u) | 2u;
    }
    c->z = c->r[A8] == 0;
    gsp_st(c, address, 0, c->r[A8]);
    return sleep(c, prompt.sleep, 3, Bright ? cursor_dim : cursor_next);
}

int start_cursor_flash(gsp_t *c)
{
    GSP_NZ(c, c->r[A10]);
    c->v = 0;
    if (!c->r[A10]) {
        native::hit(cursorSkipped);
        return die(c, prompt.suicide);
    }
    c->r[A10] = prompt.cursors;
    if (c->r[A11]) c->r[A10] = gsp_add(c, c->r[A10], 64, 0);
    if (!call(c, prompt.sound, {{A0, 0xcb}})) return 1;
    c->r[A9] = rd_long(c, c->r[A10]);
    c->r[A14] = 0x0101;
    gsp_st(c, c->r[A9] + eq::display::OCONST, 0, c->r[A14]);
    c->r[A11] = 3;
    return cursor_phase<true>(c);
}

int finish_cursor_blink(gsp_t *c)
{
    if (--c->r[A11]) return cursor_phase<true>(c);
    return die(c, prompt.suicide);
}

constexpr uint32_t kScroll = 0xff9b68d0u, kScrolled = 0xff9b69d0u, kScrollWake = 0xff9b6a10u;
constexpr uint32_t kScrollDone = 0xff9b6a20u, kPlaced = 0xff9b6ab0u, kAsk = 0xff9b6af0u;
constexpr uint32_t kWaitChoice = 0xff9b6bd0u, kChoiceSound = 0xff9b6c40u;
constexpr uint32_t kReadButtons = 0xff9b6cb0u, kButtons = 0xff9b6ce0u, kStick = 0xff9b6d20u, kPicked = 0xff9b6e10u;
native::Probe scrollTick("get ready: the question box comes down: a tick"), independent("get ready: the question box: ind_select"),
              boxTick("get ready: question box: a tick");

int place_prompt(gsp_t *c)
{
    c->r[A0] = native::mov(c, 255u << 16);
    gsp_st(c, prompt.world_y, 1, c->r[A0]);
    return native::call_original(c, prompt.background_update, kPlaced);
}

int scroll_prompt(gsp_t *c)
{
    native::hit(scrollTick);
    c->r[A0] = gsp_add(c, rd_long(c, prompt.world_y), 24u << 16, 0);
    gsp_st(c, prompt.world_y, 1, c->r[A0]);
    gsp_sub(c, c->r[A0], 252u << 16, 0);
    if (c->n == c->v) return place_prompt(c);
    return native::call_original(c, prompt.background_update, kScrolled);
}

int wait_choice(gsp_t *c)
{
    if (gsp_sub(c, c->r[A10], c->r[A9], 0) == 0) return sleep(c, prompt.sleep, 1, kReadButtons);
    c->r[A0] = native::mov(c, 0xc7);
    return native::call_original(c, prompt.sound, kChoiceSound);
}

int highlight_choice(gsp_t *c)
{
    c->r[A10] = native::mov(c, c->r[A9]);
    {
        Frame highlight_frame(c);
        if (!highlight_prompt(c)) return 1;
    }
    return sleep(c, prompt.sleep, 1, kReadButtons);
}

int ask_question(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, prompt.question_type, 0);
    if (c->r[A14]) {
        native::hit(independent);
        c->r[A7] = gsp_add(c, 0xff9b6b40u, 0x60, 0);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        return native::continue_original(c, prompt.ind_select);
    }
    c->r[A11] = native::mov(c, 4 * eq::display::TSEC);
    return wait_choice(c);
}

int read_buttons(gsp_t *c)
{
    native::hit(boxTick);
    return native::call_original(c, prompt.buttons, kButtons);
}

int after_buttons(gsp_t *c)
{
    if (!c->z) return native::continue_original(c, kPicked);
    return native::call_original(c, prompt.sticks, kStick);
}

int after_stick(gsp_t *c)
{
    if (c->z) {
        if (!--c->r[A11]) return native::continue_original(c, kPicked);
    } else if (c->r[A0] & 1u) {
        c->r[A9] &= ~1u;
    } else if (c->r[A0] & 2u) {
        c->r[A9] |= 1u;
    }
    return wait_choice(c);
}


uint32_t palette_wake;
native::Probe paletteStep("palette_cycle: a step");

int next_prompt_palette(gsp_t *c)
{
    // Both prompt palette tables wrap at their zero terminator.
    auto palette = rd_long(c, c->r[A10]);
    if (!palette) {
        c->r[A10] = c->r[A8];
        c->r[A11] = c->r[A9];
        palette = rd_long(c, c->r[A10]);
    }
    c->r[A10] += 32;
    native::hit(paletteStep);
    if (!call(c, prompt.palette, {{A0, palette}})) return 1; // TODO(pal): call -> C++
    for (const auto offset : {0u, 32u}) {
        c->r[A14] = rd_long(c, c->r[A11] + offset);
        wr_word(c, c->r[A14] + eq::display::OPAL, c->r[A0]);
    }
    GSP_NZ(c, c->r[A14]);
    c->v = 0;
    return sleep(c, prompt.sleep, 4, palette_wake);
}

int start_palette_cycle(gsp_t *c)
{
    c->r[A10] = c->r[A8];
    c->r[A11] = c->r[A9];
    return next_prompt_palette(c);
}

} // namespace

bool register_match_prompt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    text_dim = s("PROGRESS::__blk423.flash_it_loop.wake1");
    text_next = s("PROGRESS::__blk423.flash_it_loop.wake2");
    after_flash_return = s("belt_prompt_setup");
    cursor_dim = s("PROGRESS::__blk462.fp_loop.wake1");
    cursor_next = s("PROGRESS::__blk462.fp_loop.wake2");
    palette_wake = s("PROGRESS::__blk423.pc_loop.wake");
    prompt = {s("sel_objects"), s("pal_getf"), s("PRCSLP"), s("DPLT_P2P"), s("DPLT_W_P"), s("WSF_Y_P"), s("WSF_W_P"),
              s("pcurs_obj"), s("triple_sound"), s("SUCIDE"), s("palette_cycle"), s("WORLDTLY"), s("BGND_UD1"),
              s("hilight"), s("question_type"), s("ind_select"), s("get_all_buttons_cur"), s("get_all_sticks_cur")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("hilight"), [](gsp_t *c) { return highlight_prompt(c) ? returns(c) : 1; }, "hilight"},
        {s("flash_it"), start_flash, "flash_it"},
        {text_dim, flash_phase<false>, "flash_it: dim"}, {text_next, finish_flash, "flash_it: next blink"},
        {s("set_pcurs_pos"), [](gsp_t *c) { return position_cursors(c) ? returns(c) : 1; }, "set_pcurs_pos"},
        {s("flash_pcurs"), start_cursor_flash, "flash_pcurs"}, {cursor_dim, cursor_phase<false>, "flash_pcurs: dim"},
        {cursor_next, finish_cursor_blink, "flash_pcurs: next blink"},
        {kScroll, scroll_prompt, "prompt: scroll in"}, {kScrollWake, scroll_prompt, "prompt: next scroll"},
        {kScrolled, [](gsp_t *c){ return sleep(c, prompt.sleep, 1, kScrollWake); }, "prompt: scroll sleep"},
        {kScrollDone, place_prompt, "prompt: place"}, {kPlaced, [](gsp_t *c){ return sleep(c, prompt.sleep, 1, kAsk); }, "prompt: placed"},
        {kAsk, ask_question, "prompt: ask"}, {kWaitChoice, wait_choice, "prompt: wait for choice"},
        {kChoiceSound, highlight_choice, "prompt: choice sound"},
        {kReadButtons, read_buttons, "prompt: read buttons"}, {kButtons, after_buttons, "prompt: check buttons"},
        {kStick, after_stick, "prompt: move choice"},
        {prompt.palette_cycle, start_palette_cycle, "palette_cycle"},
        {palette_wake, next_prompt_palette, "palette_cycle: wake"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

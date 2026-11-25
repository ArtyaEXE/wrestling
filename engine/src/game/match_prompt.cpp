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
constexpr uint32_t palette_returns[] = {0xff9b4990u, 0xff9b4a80u, 0xff9b4b70u, 0xff9b4c60u};
constexpr uint32_t kBright = 0xff9b4dd0u, kDim = 0xff9b4eb0u, kFlashed = 0xff9b4f90u, kAfterFlashReturn = 0xff9b4fe0u;
native::Probe highlighted("hilight: choice"), blink("flash_it: a flash");

uint32_t next_object(gsp_t *c)
{
    const auto object = native::mov_ld(c, c->r[A10], 1);
    c->r[A10] += c->fs[1];
    return object;
}

template<unsigned Index>
int choose_palette(gsp_t *c)
{
    const bool selected = (c->r[A9] == 0) == (Index < 2);
    const auto palette = (Index & 1) ? (selected ? prompt.yellow_text : prompt.white_text)
                                     : (selected ? prompt.top_plate : prompt.white_plate);
    c->r[A0] = native::mov(c, palette);
    return native::call_original(c, prompt.palette, palette_returns[Index]);
}

template<unsigned Index>
int apply_palette(gsp_t *c)
{
    c->r[A11] = next_object(c);
    gsp_st(c, c->r[A11] + eq::display::OPAL, 0, c->r[A0]);
    if constexpr (Index < 3) {
        return choose_palette<Index + 1>(c);
    } else {
        native::pop_regs(c, {A11, A10, A9, A0});
        return returns(c);
    }
}

int highlight(gsp_t *c)
{
    native::hit(highlighted);
    auto &r = c->r;
    native::push_regs(c, {A0, A9, A10, A11});
    r[A10] = prompt.objects;
    for (unsigned slot = 0; slot < 8; ++slot) {
        r[A11] = next_object(c);
        const auto control = rd_word(c, r[A11] + eq::display::OCTRL);
        const bool middle = slot >= 2 && slot < 6;
        r[A14] = middle == (r[A9] != 0) ? control | 2u : control & ~2u;
        gsp_st(c, r[A11] + eq::display::OCTRL, 0, r[A14]);
    }
    return choose_palette<0>(c);
}

template<bool Bright>
int flash_phase(gsp_t *c)
{
    if constexpr (Bright) native::hit(blink);
    const auto address = c->r[A8] + eq::display::OCTRL;
    const auto control = native::mov_ld(c, address, 0);
    c->r[A9] = Bright ? (control | 8u) & ~2u : (control & ~8u) | 2u;
    c->z = c->r[A9] == 0;
    gsp_st(c, address, 0, c->r[A9]);
    return sleep(c, prompt.sleep, 3, Bright ? kDim : kFlashed);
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
    c->r[A9] = native::mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = kAfterFlashReturn;
    return 1;
}
constexpr uint32_t cursor_sound_returns[] = {0xff9b8930u, 0xff9b8ae0u};
constexpr uint32_t kCursorSound = 0xff9b85a0u, kCursorBright = 0xff9b8600u;
constexpr uint32_t kCursorDim = 0xff9b86e0u, kCursorFlashed = 0xff9b87a0u;
native::Probe cursorMoved("set_pcurs_pos: changed row"), cursorSkipped("flash_pcurs: nothing picked"),
              cursorBlink("flash_pcurs: a flash");

uint32_t next_cursor(gsp_t *c)
{
    const auto object = native::mov_ld(c, c->r[A8], 1);
    c->r[A8] += c->fs[1];
    return object;
}

template<unsigned Player> int position_cursor(gsp_t *c);

template<unsigned Player>
int write_cursor_row(gsp_t *c)
{
    gsp_st(c, c->r[A0] + eq::display::OYPOS, 0, c->r[A1]);
    c->r[A0] = next_cursor(c);
    c->r[A1] = gsp_sub(c, c->r[A1], 8, 0);
    gsp_st(c, c->r[A0] + eq::display::OYPOS, 0, c->r[A1]);
    if constexpr (Player == 0) return position_cursor<1>(c);
    return returns(c);
}

template<unsigned Player>
int after_cursor_sound(gsp_t *c)
{
    c->r[A1] = native::pop_l(c);
    c->r[A0] = native::pop_l(c);
    return write_cursor_row<Player>(c);
}

template<unsigned Player>
int position_cursor(gsp_t *c)
{
    if constexpr (Player == 0) c->r[A8] = prompt.cursors;
    c->r[A0] = next_cursor(c);
    c->r[A1] = (c->r[A9] & (1u << Player)) ? 184 + 256 : 93 + 256;
    c->r[A2] = native::mov_ld(c, c->r[A0] + eq::display::OYPOS, 0);
    if (gsp_sub(c, c->r[A2], c->r[A1], 0) == 0) return write_cursor_row<Player>(c);
    native::hit(cursorMoved);
    native::push_l(c, c->r[A0]);
    native::push_l(c, c->r[A1]);
    c->r[A0] = native::mov(c, 0xc7);
    return native::call_original(c, prompt.sound, cursor_sound_returns[Player]);
}

template<bool Bright>
int cursor_phase(gsp_t *c)
{
    const auto address = c->r[A9] + eq::display::OCTRL;
    if constexpr (Bright) {
        native::hit(cursorBlink);
        c->r[A8] = (native::mov_ld(c, address, 0) | 8u) & ~2u;
    } else {
        // The dim phase uses the value saved before sleep, even if the object changed.
        c->r[A8] = (c->r[A8] & ~8u) | 2u;
    }
    c->z = c->r[A8] == 0;
    gsp_st(c, address, 0, c->r[A8]);
    return sleep(c, prompt.sleep, 3, Bright ? kCursorDim : kCursorFlashed);
}

int start_cursor_flash(gsp_t *c)
{
    if (!native::mov(c, c->r[A10])) {
        native::hit(cursorSkipped);
        return die(c, prompt.suicide);
    }
    c->r[A10] = prompt.cursors;
    if (c->r[A11]) c->r[A10] = gsp_add(c, c->r[A10], 64, 0);
    c->r[A0] = native::mov(c, 0xcb);
    return native::call_original(c, prompt.sound, kCursorSound);
}

int light_cursor(gsp_t *c)
{
    c->r[A9] = native::mov_ld(c, c->r[A10], 1);
    c->r[A14] = native::mov(c, 0x0101);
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
constexpr uint32_t kWaitChoice = 0xff9b6bd0u, kChoiceSound = 0xff9b6c40u, kChoiceSleep = 0xff9b6c70u;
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
    return native::call_original(c, prompt.highlight, kChoiceSleep);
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


constexpr uint32_t kPaletteNext = 0xff9b5490u, kPaletteFound = 0xff9b54e0u, kPaletteWake = 0xff9b5590u;
native::Probe paletteStep("palette_cycle: a step");

int next_prompt_palette(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, c->r[A10], 1);
    c->r[A10] += c->fs[1];
    if (!c->r[A0]) return native::continue_original(c, prompt.palette_cycle);
    native::hit(paletteStep);
    return native::call_original(c, prompt.palette, kPaletteFound);
}

int start_palette_cycle(gsp_t *c)
{
    c->r[A10] = c->r[A8];
    c->r[A11] = c->r[A9];
    return next_prompt_palette(c);
}

int apply_pair_palette(gsp_t *c)
{
    for (const auto offset : {0u, 32u}) {
        c->r[A14] = native::mov_ld(c, c->r[A11] + offset, 1);
        gsp_st(c, c->r[A14] + eq::display::OPAL, 0, c->r[A0]);
    }
    return sleep(c, prompt.sleep, 4, kPaletteWake);
}

} // namespace

bool register_match_prompt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    prompt = {s("sel_objects"), s("pal_getf"), s("PRCSLP"), s("DPLT_P2P"), s("DPLT_W_P"), s("WSF_Y_P"), s("WSF_W_P"),
              s("pcurs_obj"), s("triple_sound"), s("SUCIDE"), s("palette_cycle"), s("WORLDTLY"), s("BGND_UD1"),
              s("hilight"), s("question_type"), s("ind_select"), s("get_all_buttons_cur"), s("get_all_sticks_cur")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("hilight"), highlight, "hilight"}, {palette_returns[0], apply_palette<0>, "hilight: top plate"},
        {palette_returns[1], apply_palette<1>, "hilight: top text"}, {palette_returns[2], apply_palette<2>, "hilight: bottom plate"},
        {palette_returns[3], apply_palette<3>, "hilight: bottom text"}, {s("flash_it"), start_flash, "flash_it"},
        {kBright, flash_phase<true>, "flash_it: brighten"}, {kDim, flash_phase<false>, "flash_it: dim"},
        {kFlashed, finish_flash, "flash_it: next blink"},
        {s("set_pcurs_pos"), position_cursor<0>, "set_pcurs_pos"},
        {cursor_sound_returns[0], after_cursor_sound<0>, "set_pcurs_pos: first row"},
        {cursor_sound_returns[1], after_cursor_sound<1>, "set_pcurs_pos: second row"},
        {s("flash_pcurs"), start_cursor_flash, "flash_pcurs"}, {kCursorSound, light_cursor, "flash_pcurs: set white"},
        {kCursorBright, cursor_phase<true>, "flash_pcurs: brighten"}, {kCursorDim, cursor_phase<false>, "flash_pcurs: dim"},
        {kCursorFlashed, finish_cursor_blink, "flash_pcurs: next blink"},
        {kScroll, scroll_prompt, "prompt: scroll in"}, {kScrollWake, scroll_prompt, "prompt: next scroll"},
        {kScrolled, [](gsp_t *c){ return sleep(c, prompt.sleep, 1, kScrollWake); }, "prompt: scroll sleep"},
        {kScrollDone, place_prompt, "prompt: place"}, {kPlaced, [](gsp_t *c){ return sleep(c, prompt.sleep, 1, kAsk); }, "prompt: placed"},
        {kAsk, ask_question, "prompt: ask"}, {kWaitChoice, wait_choice, "prompt: wait for choice"},
        {kChoiceSound, highlight_choice, "prompt: choice sound"},
        {kChoiceSleep, [](gsp_t *c){ return sleep(c, prompt.sleep, 1, kReadButtons); }, "prompt: wait for input"},
        {kReadButtons, read_buttons, "prompt: read buttons"}, {kButtons, after_buttons, "prompt: check buttons"},
        {kStick, after_stick, "prompt: move choice"},
        {prompt.palette_cycle, start_palette_cycle, "palette_cycle"}, {kPaletteNext, next_prompt_palette, "palette_cycle: next"},
        {kPaletteFound, apply_pair_palette, "palette_cycle: update both sprites"}, {kPaletteWake, next_prompt_palette, "palette_cycle: wake"}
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

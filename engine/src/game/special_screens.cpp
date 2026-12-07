// SPECIAL.ASM: ending credit lines and the ring apron palette processes.
#include "game/match_flow.h"
#include "game/background.h"
#include "game/text_render.h"
#include "game/display.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette_tasks.h"
#include "game/screen_wipe.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
SkirtPalettes skirts;
namespace {
struct {
    uint32_t sleep, end, mode, sky, halt, flip, bounds, world_x, world_y, modules, backdrop, bits, back_list;
    uint32_t display_entry, display_wake[2], after_return;
    uint32_t lines, setup, id, color, gold, ruby, code, rotate, line_wake, clear;
} credits;
native::Probe credit_line("ending credits: line"), new_back("ending credits: replace background"),
              backdrop_returned("shared backdrop: direct return"),
              skirt_set("ring skirts: palette"), skirt_full("ring skirts: queue full");

bool replace_background(gsp_t *c)
{
    native::hit(new_back);
    save_register(c, c->r[A8]);
    { Frame frame(c); clear_background_bits(c, credits.bits); }
    auto sprite = rd_long(c, rd_long(c, credits.back_list));
    while (sprite) {
        c->r[A9] = rd_long(c, sprite);
        c->r[A0] = sprite;
        { Frame frame(c); if (!delete_object(c, sprite, ObjectList::background)) return false; }
        sprite = c->r[A9];
    }
    wr_long(c, credits.modules, c->r[A5]);
    if (!call_cpp<update_main_background>(c)) return false;
    c->r[A8] = restore_register(c);
    return true;
}

int show_line(gsp_t *c)
{
    const auto row = c->r[A8];
    c->r[A8] += 32;
    c->r[A4] = gsp_add(c, rd_long(c, row), 1, 0);
    if (c->r[A4] == 0) return finish_ending_credits(c, credits.clear);
    native::hit(credit_line);
    --c->r[A4];
    wr_word(c, credits.id, c->r[A10]);
    // The preceding row's delay marks the first line in a new section.
    c->r[A0] = rd_word(c, row - 32);
    const bool section = gsp_sub(c, c->r[A0], 120, 0) == 0;
    c->r[A3] = section ? credits.ruby : credits.gold;
    if (section) set_result_flags(c, c->r[A3]);
    wr_long(c, credits.color, c->r[A3]);
    if (!call_cpp<print_centered_text>(c)) return 1;
    c->r[A9] = 179;
    if (!create(c, eq::game::MESSAGE_PID, credits.rotate)) return 1;
    c->r[A5] = rd_long(c, c->r[A8]);
    c->r[A8] += 32;
    if (c->r[A5] && !call_cpp<replace_background>(c)) return 1;
    const auto delay = rd_long(c, c->r[A8]);
    c->r[A8] += 32;
    set_result_flags(c, delay);
    return sleep(c, credits.sleep, delay, credits.line_wake);
}

int begin_lines(gsp_t *c)
{
    c->r[A8] = credits.lines;
    c->r[A10] = eq::game::TYPTEXT + 1;
    if (!create(c, 0, credits.code) || !call_cpp<setup_message>(c, {{A2, credits.setup}})) return 1;
    return show_line(c);
}

int blank_backdrop(gsp_t *c)
{
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::generic_display);
}
int backdrop_wiped(gsp_t *c)
{
    c->r[A0] = 1;
    c->z = 1; // CLR followed by MOVK 1.
    wr_word(c, credits.halt, 0);
    wr_word(c, credits.mode, 0);
    wr_word(c, credits.sky, 0);
    wr_word(c, credits.flip, 1);
    return sleep(c, credits.sleep, 2, credits.display_wake[0]);
}
int build_backdrop(gsp_t *c)
{
    wr_long(c, credits.bounds, eq::display::SCRNEND);
    wr_long(c, credits.world_x, 0);
    wr_long(c, credits.world_y, 0);
    wr_long(c, credits.modules, credits.backdrop);
    if (!call_cpp<update_main_background>(c)) return 1;
    return sleep(c, credits.sleep, 2, credits.display_wake[1]);
}
int open_backdrop(gsp_t *c)
{
    if (!set_game_display_blank(c, false)) return 1;
    using Exit = NestedScreenExit;
    if (translated_modules()) {
        const auto parent = restore_process_word(c);
        c->r[A7] = credits.after_return;
        if (parent == legacy_nested_screen_return(Exit::credits_backdrop)) return begin_lines(c);
        set_program_counter(c, parent);
        if (parent == legacy_nested_screen_return(Exit::game_over_backdrop) && find_native_entry(parent))
            return finish_game_over_backdrop(c);
        return 1;
    }
    const auto exit = end_nested_screen(c, {Exit::credits_backdrop, Exit::game_over_backdrop, Exit::hidden_backdrop});
    if (!exit) return invalid_presentation(c);
    c->r[A7] = credits.after_return;
    native::hit(backdrop_returned);
    switch (*exit) {
    case Exit::credits_backdrop: return begin_lines(c);
    case Exit::game_over_backdrop: return finish_game_over_backdrop(c);
    case Exit::hidden_backdrop: return finish_hidden_backdrop(c);
    case Exit::story_pages: break;
    }
    return invalid_presentation(c);
}

} // namespace

void bind_skirts(const Symbols &s)
{
    skirts = {s("WHICH_SKIRT_PAL"), s("SKIRTS"), s("SKIRTS_DEST"), s("CHANGE_NUMBERS"),
              s("SPECIAL::DO_PAL_AGAIN.wake"), s("PRCSLP"), s("SUCIDE")};
}

bool init_skirts(gsp_t *c)
{
    c->r[A9] = skirts.destinations;
    for (c->r[A10] = 4; c->r[A10]; --c->r[A10]) {
        const auto pal = rd_long(c, c->r[A9]);
        c->r[A9] += 32;
        load_game_palette(c, pal);
    }
    return true;
}

void observe_skirt_upload() { native::hit(skirt_set); }
void observe_skirt_retry() { native::hit(skirt_full); }

std::optional<PaletteTransfer> advance_skirt_palettes(gsp_t *c, ProcessLocals &locals,
                                                    std::optional<PaletteTransfer> pending)
{
    while (locals.a10) {
        if (!pending) {
            const auto slot = find_palette_slot(c, rd_long(c, locals.a9));
            const auto start = static_cast<uint32_t>(static_cast<int16_t>(read_raw(c, locals.a11, 16)));
            const auto count = static_cast<uint32_t>(static_cast<int16_t>(read_raw(c, locals.a11 + 16, 16)));
            pending = PaletteTransfer{rd_long(c, locals.a8) + 16, (slot ? slot->bank << 8 : 0) | start, count};
            locals.a8 += 32;
            locals.a9 += 32;
            locals.a11 += 32;
        }
        if (!queue_palette_transfer(c, pending->source, pending->destination, pending->colors)) {
            observe_skirt_retry();
            return pending;
        }
        observe_skirt_upload();
        pending.reset();
        --locals.a10;
    }
    return std::nullopt;
}

bool start_skirt_palettes(gsp_t *c, ProcessLocals &locals, bool reapply)
{
    uint32_t index = static_cast<int16_t>(read_raw(c, skirts.choice, 16));
    if (!reapply) {
        if (index) --index;
        else {
            wr_word(c, skirts.choice, 1);
            if (!roll_chance(c, 50)) return false;
            index = draw_zero_to(c, 8);
        }
        wr_word(c, skirts.choice, index);
    }
    locals = {skirts.sources + index * 128, skirts.destinations, 4, skirts.ranges};
    return true;
}

int start_shared_backdrop(gsp_t *c, NestedScreenExit exit)
{
    if (!begin_nested_screen(c, exit)) return 1;
    if (translated_modules() && exit != NestedScreenExit::credits_backdrop) {
        set_program_counter(c, credits.display_entry);
        if (exit == NestedScreenExit::hidden_backdrop) return 1;
        const auto *entry = find_native_entry(program_counter(c));
        if (!entry || entry->fn != blank_backdrop) return 1;
    }
    return blank_backdrop(c);
}

int start_ending_credits(gsp_t *c)
{
    return start_shared_backdrop(c, NestedScreenExit::credits_backdrop);
}

bool register_special_screens(const Symbols &s)
{
    bind_text_render(s);
    bind_process_lists(s);
    bind_object_lists(s);
    bind_background_scene(s);
    bind_random(s);
    bind_nested_screen_returns(s);
    bind_screen_wipe(s, WipeCaller::generic_display, "GENERIC_DISPLAY", "ATTRACT::GENERIC_DISPLAY.after_wipeout", backdrop_wiped);
    credits = {s("PRCSLP"), s("SUCIDE"), s("dtype"), s("IRQSKYE"), s("HALT"), s("dpageflip"),
               s("SCRNLR"), s("WORLDTLX"), s("WORLDTLY"), s("BAKMODS"), s("hstd_mod"), s("BAKBITS"), s("BAKLST"),
               s("GENERIC_DISPLAY"), {s("ATTRACT::GENERIC_DISPLAY.wake1"), s("ATTRACT::GENERIC_DISPLAY.wake2")},
               s("ERRORLOG"), s("TEXT_LIST"), s("__blk1130#SETUP_LINE"),
               s("mess_objid"), s("message_palette"), s("GOLD"), s("RUBYPAL"),
               s("ck_octopus2"), s("MAKE_TEXT_MOVE"), s("SPECIAL::NO_NEW_BACK.wake"), s("CLEAR_BAKGROUND_OBJ")};
    bind_skirts(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {credits.display_entry, blank_backdrop}, {credits.display_wake[0], build_backdrop}, {credits.display_wake[1], open_backdrop},
        {s("CREATE_TEXT_LINE"), start_ending_credits},
        {credits.line_wake, [](gsp_t *c){ ++c->r[A10]; return show_line(c); }},
        {credits.clear, [](gsp_t *c){ return replace_background(c) ? returns(c) : 1; }}
    };
    if (!s.error.empty()) return false;
    for (auto [addr, fn] : entries)
        if (!register_native_entry(addr, fn, "SPECIAL: credits and ring skirts")) {
            s.error = "cannot register credits and ring skirts";
            return false;
        }
    return register_skirt_tasks(s);
}
} // namespace wwf::game

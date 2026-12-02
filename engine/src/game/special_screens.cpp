// SPECIAL.ASM: ending credit lines and the ring apron palette processes.
#include "game/match_flow.h"
#include "game/background.h"
#include "game/text_render.h"
#include "game/display.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "game/screen_wipe.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, end, mode, sky, halt, flip, bounds, world_x, world_y, modules, backdrop, bits, back_list;
    uint32_t display_wake[2], after_display, after_return;
    uint32_t lines, setup, id, color, gold, ruby, code, rotate, line_wake, clear;
} credits;
struct { uint32_t choice, sources, destinations, ranges, retry; } skirts;
native::Probe credit_line("ending credits: line"), new_back("ending credits: replace background"),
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
    if (c->z) {
        c->pc = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
        c->r[A7] = credits.clear; // Instruction after RETP.
        return resume_game_flow(c);
    }
    native::hit(credit_line);
    --c->r[A4];
    wr_word(c, credits.id, c->r[A10]);
    // The preceding row's delay marks the first line in a new section.
    c->r[A0] = rd_word(c, row - 32);
    gsp_sub(c, c->r[A0], 120, 0);
    c->r[A3] = c->z ? credits.ruby : credits.gold;
    if (c->z) set_result_flags(c, c->r[A3]);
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
    const auto parent = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = credits.after_return;
    if (parent == credits.after_display) return begin_lines(c);
    return finish_game_over_backdrop(c, parent);
}

} // namespace

void bind_skirts(const Symbols &s)
{
    skirts = {s("WHICH_SKIRT_PAL"), s("SKIRTS"), s("SKIRTS_DEST"), s("CHANGE_NUMBERS"), s("SPECIAL::DO_PAL_AGAIN.wake")};
}

bool init_skirts(gsp_t *c)
{
    c->r[A9] = skirts.destinations;
    for (c->r[A10] = 4; c->r[A10]; --c->r[A10]) {
        const auto pal = rd_long(c, c->r[A9]);
        c->r[A9] += 32;
        if (!call_cpp<get_foreground_palette>(c, {{A0, pal}})) return false;
    }
    return true;
}

namespace {
int apply_skirts(gsp_t *c, bool retry)
{
    do {
        if (!retry) {
            c->r[A0] = rd_long(c, c->r[A9]);
            c->r[A9] += 32;
            { Frame frame(c); find_palette(c); }
            c->r[A1] = (c->r[A0] & ~127u) | rd_word(c, c->r[A11]);
            c->r[A0] = gsp_add(c, rd_long(c, c->r[A8]), 16, 0);
            c->r[A8] += 32;
            c->r[A2] = rd_word(c, c->r[A11] + 16);
            c->r[A11] += 32;
        }
        { Frame frame(c); queue_palette(c); }
        if (c->z) {
            native::hit(skirt_full);
            for (auto r : {A0, A1, A2}) {
                c->r[A12] -= 32;
                wr_long(c, c->r[A12], c->r[r]);
            }
            return sleep(c, credits.sleep, 1, skirts.retry);
        }
        native::hit(skirt_set);
        retry = false;
    } while (--c->r[A10]);
    return die(c, credits.end);
}

template<bool Reapply>
int change_skirts(gsp_t *c)
{
    auto index = rd_word(c, skirts.choice);
    if (!Reapply) {
        if (index) --index;
        else {
            wr_word(c, skirts.choice, 1);
            if (!roll_chance(c, 50)) return die(c, credits.end);
            c->r[A0] = 8;
            { Frame frame(c); rndrng0(c); }
            index = c->r[A0];
        }
        wr_word(c, skirts.choice, index);
    }
    c->r[A8] = skirts.sources + index * 128;
    c->r[A9] = skirts.destinations;
    c->r[A11] = skirts.ranges;
    c->r[A10] = 4;
    return apply_skirts(c, false);
}
int retry_skirts(gsp_t *c)
{
    for (auto r : {A2, A1, A0}) {
        c->r[r] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
    return apply_skirts(c, true);
}
} // namespace

int start_game_over_backdrop(gsp_t *c)
{
    const auto *entry = gsp_native_find_entry(c->pc);
    return entry && entry->fn == blank_backdrop ? blank_backdrop(c) : 1;
}

int start_ending_credits(gsp_t *c)
{
    push_process_return(c,credits.after_display);
    return blank_backdrop(c);
}

bool register_special_screens(const Symbols &s)
{
    bind_text_render(s);
    bind_process_lists(s);
    bind_object_lists(s);
    bind_background_scene(s);
    bind_random(s);
    bind_screen_wipe(s, WipeCaller::generic_display, "GENERIC_DISPLAY", "ATTRACT::GENERIC_DISPLAY.after_wipeout", backdrop_wiped);
    credits = {s("PRCSLP"), s("SUCIDE"), s("dtype"), s("IRQSKYE"), s("HALT"), s("dpageflip"),
               s("SCRNLR"), s("WORLDTLX"), s("WORLDTLY"), s("BAKMODS"), s("hstd_mod"), s("BAKBITS"), s("BAKLST"),
               {s("ATTRACT::GENERIC_DISPLAY.wake1"), s("ATTRACT::GENERIC_DISPLAY.wake2")},
               s("SPECIAL::CREATE_TEXT_LINE.after_generic_display"), s("ERRORLOG"), s("TEXT_LIST"), s("__blk1130#SETUP_LINE"),
               s("mess_objid"), s("message_palette"), s("GOLD"), s("RUBYPAL"),
               s("ck_octopus2"), s("MAKE_TEXT_MOVE"), s("SPECIAL::NO_NEW_BACK.wake"), s("CLEAR_BAKGROUND_OBJ")};
    bind_skirts(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("GENERIC_DISPLAY"), blank_backdrop}, {credits.display_wake[0], build_backdrop}, {credits.display_wake[1], open_backdrop},
        {s("CREATE_TEXT_LINE"), start_ending_credits},
        {credits.line_wake, [](gsp_t *c){ ++c->r[A10]; return show_line(c); }},
        {credits.clear, [](gsp_t *c){ return replace_background(c) ? returns(c) : 1; }},
        {s("INIT_SKIRTS"), [](gsp_t *c){ return init_skirts(c) ? returns(c) : 1; }},
        {s("CHANGE_SKIRTS"), change_skirts<false>}, {s("CHANGE_SKIRTS2"), change_skirts<true>}, {skirts.retry, retry_skirts}
    };
    if (!s.error.empty()) return false;
    for (auto [addr, fn] : entries)
        if (!gsp_native_register_entry(addr, fn, "SPECIAL: credits and ring skirts")) {
            s.error = "cannot register credits and ring skirts";
            return false;
        }
    return true;
}
} // namespace wwf::game

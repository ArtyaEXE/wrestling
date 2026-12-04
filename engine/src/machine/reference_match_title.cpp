// LIFEBAR.ASM: the match title alternates red and white while the announcer introduces the match.
#include "game/button_wait.h"
#include "game/match_title.h"
#include "game/palette.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
bool create_title_sprite(gsp_t *c);
bool register_match_announcement(const SymbolLookup &sym, std::string &error);

namespace {
struct { uint32_t objects, red, white, sleep, die, start_wake, red_wake, white_wake; } title;
struct {
    uint32_t entry, number, plate, plate_palette, digits[4], digit_palette, enter_wake, exit_wake, after_wait,
             after_create, after_digit, after_plate;
} round_display;
native::Probe round_in("DO_ROUNDS: slide in"), round_out("DO_ROUNDS: slide out");
native::Probe painted("blink_font: match title text"), skipped("blink_font: unrelated object"),
              finished("blink_font: last white phase");

int show_title_color(gsp_t *c, bool red)
{
    auto &r = c->r;
    const auto color = load_palette_color(c, red ? title.red : title.white);
    constexpr auto text = eq::game::CLSNEUT | eq::game::TYPTEXT | eq::game::SUBMES1;
    r[A11] = title.objects;
    for (;;) {
        r[A8] = gsp_ld(c,r[A11],1);
        set_result_flags(c,r[A8]);
        r[A11] += c->fs[1];
        if (!r[A8]) break;
        r[A14] = rd_word(c, r[A8] + eq::display::OID);
        if (!gsp_sub(c, r[A14], text, 0)) {
            native::hit(painted);
            gsp_st(c, r[A8] + eq::display::OPAL, 0, color);
        } else native::hit(skipped);
    }
    return sleep(c, title.sleep, red ? 4 : 7, red ? title.red_wake : title.white_wake);
}

int begin_blinks(gsp_t *c)
{
    c->r[A10] = 20;
    return show_title_color(c, true);
}

int next_blink(gsp_t *c)
{
    if (--c->r[A10]) return show_title_color(c, true);
    native::hit(finished);
    return die(c, title.die);
}
int slide_round(gsp_t *c, bool entering)
{
    auto &r = c->r;
    native::hit(entering ? round_in : round_out);
    const auto target = (entering ? 190u : 300u) << 16;
    r[A1] = gsp_ld(c, r[A8] + eq::display::OYVAL, 1);
    r[A0] = gsp_sra(c, gsp_sub(c, target, r[A1], 0), 3);
    for (auto sprite : {r[A8], r[A9]}) {
        const auto pos = sprite + eq::display::OYVAL;
        r[A2] = gsp_add(c, gsp_ld(c, pos, 1), r[A0], 0);
        gsp_st(c, pos, 1, r[A2]);
    }
    return sleep(c, title.sleep, 1, entering ? round_display.enter_wake : round_display.exit_wake);
}

int start_round_display(gsp_t *c)
{
    auto &r = c->r;
    auto sprite = [&](uint32_t image, uint32_t palette, uint32_t depth) {
        r[A0] = 200u << 16;
        r[A1] = 255u << 16;
        r[A2] = image;
        r[B0] = palette;
        r[A3] = depth;
        if (!call_cpp<create_title_sprite>(c)) return false;
        r[A0] = 0;
        c->z = 1;
        gsp_st(c, r[A8] + eq::display::OID, 0, 0);
        return true;
    };
    if (!sprite(round_display.plate, round_display.plate_palette, 0x1800)) return 1;
    save_register(c, r[A8]);
    const auto number = rd_word(c, round_display.number);
    const auto index = number >= 1 && number <= 3 ? number-1 : 3;
    if (!sprite(round_display.digits[index], round_display.digit_palette, 0x1801)) return 1;
    r[A9] = restore_register(c);
    r[A10] = 20;
    return slide_round(c, true);
}

int continue_round_display(gsp_t *c, bool entering)
{
    auto &r = c->r;
    if (--r[A10]) return slide_round(c, entering);
    if (entering) return start_attract_button_wait(c, round_display.after_wait, 20);
    gsp_push(c, round_display.after_digit);
    if (!delete_object(c, r[A8])) return 1;
    gsp_pop(c);
    r[A0] = r[A9];
    gsp_push(c, round_display.after_plate);
    if (!delete_object(c, r[A0])) return 1;
    gsp_pop(c);
    return die(c, title.die);
}
} // namespace

// The same helper creates the text sprites in the match introduction and round-number displays.
bool create_title_sprite(gsp_t *c)
{
    auto &r = c->r;
    r[A4] = eq::sys::DMAWNZ | eq::display::M_SCRNREL;
    r[A5] = eq::game::CLSNEUT | eq::game::TYPTEXT | eq::game::SUBTXT;
    set_result_flags(c,r[A5]);
    r[A6] = r[A7] = 0;
    c->z = 1;
    gsp_push(c, round_display.after_create);
    if (!begin_palette_object(c)) return false;
    gsp_pop(c);
    return true;
}

bool resume_round_button_wait(gsp_t *c, uint32_t parent)
{
    if (parent != round_display.after_wait || !gsp_native_find(round_display.entry)) return false;
    c->r[A10] = 20;
    slide_round(c, false);
    return true;
}

bool register_match_title(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    round_display = {s("DO_ROUNDS"), s("current_round"), s("RNDPLAT"), s("RNDPLT_P"),
                     {s("RNDNUM_1"),s("RNDNUM_2"),s("RNDNUM_3"),s("RNDNUM_4")}, s("RNDNUM_P"),
                     s("LIFEBAR::LOOP_ROUNDS_ON.wake"), s("LIFEBAR::LOOP_ROUNDS_OFF.wake"),
                     s("LIFEBAR::LOOP_ROUNDS_ON.after_wait_on_butn"), s("LIFEBAR::__blk375#begin_obj.after_beginobjp"),
                     s("LIFEBAR::LOOP_ROUNDS_OFF.after_delobja8"), s("LIFEBAR::LOOP_ROUNDS_OFF.after_delobj")};
    title = {s("ram_lst"), s("WSF_R_P"), s("WSF_W_P"), s("PRCSLP"), s("SUCIDE"), s("LIFEBAR::blink_font.wake"),
             s("LIFEBAR::__blk375.x2.wake"), s("LIFEBAR::__blk375.x3.wake")};
    const auto blink = s("blink_font"), sprite = s("__blk375#begin_obj");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(round_display.entry, start_round_display,"DO_ROUNDS") ||
        !gsp_native_register_entry(round_display.enter_wake, [](gsp_t *c){ return continue_round_display(c,true); },"DO_ROUNDS: enter") ||
        !gsp_native_register_entry(round_display.exit_wake, [](gsp_t *c){ return continue_round_display(c,false); },"DO_ROUNDS: exit") ||
        !gsp_native_register_entry(sprite, [](gsp_t *c){ return create_title_sprite(c) ? returns(c) : 1; },"match title sprite") ||
        !gsp_native_register_entry(blink, [](gsp_t *c){ return sleep(c, title.sleep, 2, title.start_wake); }, "blink_font") ||
        !gsp_native_register_entry(title.start_wake, begin_blinks, "blink_font: start") ||
        !gsp_native_register_entry(title.red_wake, [](gsp_t *c){ return show_title_color(c, false); }, "blink_font: white") ||
        !gsp_native_register_entry(title.white_wake, next_blink, "blink_font: next cycle")) {
        error = "cannot register match title color process";
        return false;
    }
    return register_match_announcement(sym,error);
}
} // namespace wwf::game

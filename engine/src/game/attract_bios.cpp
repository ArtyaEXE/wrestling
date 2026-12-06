// ATTRACT.ASM: the wrestler bios and special moves (show_bios, show_bios_tips, show_wres_tips, MAKE_UP_LOGO), the
// designers' hints (DO_HINTS, PUT_UP_BAR, PUT_UP_TIP_NAME) and the bouncing balls behind an operator message
// (dan_test, DISPATCH, ONE_BALL).
#include "game/button_wait.h"
#include "game/screen_wipe.h"
#include "game/text_render.h"
#include "game/display.h"
#include "game/cmos.h"
#include "game/high_scores.h"
#include "game/background.h"
#include "game/sound_port.h"
#include "game/game.h"
#include "game/mproc.h"
#include "game/match_flow.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include <string>
#include <unordered_map>
#include "game/execution.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
constexpr uint32_t kBioCenter = 100, kBioY = 106, kHints = 10, kBallPid = 1, kBallId = 2;

struct {
    uint32_t prcslp, blow, next_bio, logos, mugs, att_txt, att_meter,
        attributes, attbars, bios_type, bio_data, bio_setup, pounds, feet, inches,
        ascii, x, x2, y, line_spacing, wsf10, wsf14, tips_title, tips,
        tips_line, loops, tunes, after_bios_retp, halt,
        dtype, sky, pageflip, scrnlr, world_x, world_y, bakmods, hstd_mod, top_left, bot_right, last_hint,
        hints, numbers, mvebar, shadow01, tip_pal, mugbak, mugfrnt, setup_line1, setup_line, after_hints_retp,
        logo_mod, fade_up, displayon, dispatch, after_dan_retp, one_ball, sucide,
        ball, pcnt, judder;
} a;
std::unordered_map<std::string, uint32_t> named;
uint32_t at(const char *name) { return named.at(name); }

native::Probe bios("show_bios_tips"), bio_wrap("show_bios_tips: back to the first"), wres_tips("show_wres_tips"),
    bio_text("show_bios_tips: the bio"), tune("show_bios_tips: his tune"), logo("MAKE_UP_LOGO"), hints("DO_HINTS"),
    hint_wrap("DO_HINTS: back to the first hint"), dan("dan_test"), ball("ONE_BALL"), bounce_x("ONE_BALL: bounce x"),
    bounce_y("ONE_BALL: bounce y");

uint32_t ld(gsp_t *c, uint32_t at_) { return load_field(c, at_, 1); }
void st(gsp_t *c, uint32_t at_, uint32_t v) { store_field(c, at_, 1, v); }

int nap(gsp_t *c, uint32_t ticks, const char *wake)
{
    return sleep(c, a.prcslp, ticks, at(wake));
}
// BEGINOBJ with a0, a1, a3-a7 kept (PUSH a0,a1,a3,a4,a5,a6,a7 / PULL).
bool object_kept(gsp_t *c, bool palette = false)
{
    auto &r = c->r;
    uint32_t keep[] = {r[A0], r[A1], r[A3], r[A4], r[A5], r[A6], r[A7]};
    set_stack_pointer(c, stack_pointer(c) - 7 * 32);
    if (!(palette ? call_cpp<begin_palette_object>(c) : call_cpp<begin_object>(c))) return false;
    set_stack_pointer(c, stack_pointer(c) + 7 * 32);
    int i = 0;
    for (int reg : {A0, A1, A3, A4, A5, A6, A7}) r[reg] = keep[i++];
    return true;
}
} // namespace

// MAKE_UP_LOGO: the logo a10 of table a5 (image list, x, y) at its place moved by a3 / a4, screen relative.
bool make_up_logo(gsp_t *c)
{
    auto &r = c->r;
    native::hit(logo);
    r[A10] = (r[A10] << 6) + r[A5];
    r[A9] = ld(c, r[A10]);
    r[A10] += 32;
    r[A0] = rd_word(c, r[A10]);
    r[A10] += 16;
    r[A1] = rd_word(c, r[A10]);
    r[A0] = gsp_add(c, r[A0], r[A3], 0) << 16;
    r[A1] = gsp_add(c, r[A1], r[A4], 0) << 16;
    r[A2] = ld(c, r[A9]);
    r[A9] += 32;
    r[A3] = 0;
    r[A4] = eq::sys::DMAWNZ | D::M_SCRNREL;
    r[A5] = G::CLSNEUT;
    r[A6] = 0;
    do {
        r[A10] = r[A8];
        if (!object_kept(c)) return false;
        r[A2] = ld(c, r[A9]);
        r[A9] += 32;
    } while (r[A2]);
    return true;
}

namespace {
// ---- show_bios (a0 the bio backdrop) / show_bios_tips (a0 the story backdrop) ----

bool number(gsp_t *c, uint32_t value)
{
    c->r[A0] = value;
    return call_cpp<format_decimal_text>(c, {{A1, 999}}) && call_cpp<copy_formatted_text>(c) && call_cpp<print_left_buffer>(c);
}
// A unit (" LBS." ...) after the number, small, from where the number ended.
bool unit(gsp_t *c, uint32_t text, uint32_t y)
{
    auto &r = c->r;
    st(c, a.ascii, a.wsf10);
    r[A4] = text;
    wr_word(c, a.y, y);
    r[A0] = rd_word(c, a.x2);
    wr_word(c, a.x, r[A0]);
    return call_cpp<print_left_operand>(c);
}

int bios_rest(gsp_t *c);

int bios_tips(gsp_t *c)
{
    auto &r = c->r;
    native::hit(bios);
    if (!call_cpp<prepare_pixel_wipe>(c)) return 1;
    r[A10] = gsp_sext(read_raw(c, a.next_bio, 8), 8) & 0x0F;
    r[A10] = gsp_add(c, r[A10], 1, 0);
    gsp_sub(c, r[A10], 8, 0);
    if (static_cast<int32_t>(r[A10]) >= 8) {
        native::hit(bio_wrap);
        r[A10] = 0;
    }
    save_register(c, r[A10]);
    write_raw(c, a.next_bio, 8, r[A10]);
    r[A3] = 0x18;
    r[A4] = 0x0B;
    r[A5] = a.logos;
    r[A7] = 0;
    {
        const Frame f(c);
        if (!make_up_logo(c)) return 1;
    }
    r[A10] = restore_register(c);
    save_register(c, r[A10]);
    r[A9] = ld(c, (r[A10] << 5) + a.mugs);
    r[A0] = 0x17Au << 16;
    r[A1] = 0xAFu << 16;
    r[A2] = ld(c, r[A9]);
    r[A9] += 32;
    r[A3] = 0;
    r[A4] = eq::sys::DMAWNZ | D::M_FLIPH;
    r[A5] = G::CLSNEUT;
    r[A6] = r[A7] = 0;
    do {
        if (!object_kept(c)) return 1;
        r[A2] = ld(c, r[A9]);
        r[A9] += 32;
    } while (r[A2]);
    r[A0] = 0xFFu << 16;
    r[A1] = 0xAEu << 16;
    r[A4] = eq::sys::DMAWNZ;
    r[A5] = G::CLSNEUT;
    r[A6] = r[A7] = 0;
    r[A2] = a.att_txt;
    r[A3] = 11;
    save_register(c, r[A0]);
    save_register(c, r[A1]);
    if (!call_cpp<begin_object>(c)) return 1;
    r[A1] = restore_register(c);
    r[A0] = restore_register(c);
    r[A10] = restore_register(c);
    save_register(c, r[A10]);
    r[A0] = gsp_add(c, r[A0], 61u << 16, 0);
    r[A1] = gsp_add(c, r[A1], 12u << 16, 0);
    r[A2] = a.att_meter;
    r[A3] = 11;
    r[A4] = eq::sys::DMAWNZ;
    r[A5] = G::CLSNEUT;
    r[A6] = r[A7] = 0;
    r[A9] = 4;
    r[A10] = (r[A10] << 6) + a.attributes;
    do {
        uint32_t keep[] = {r[A0], r[A1], r[A3], r[A4], r[A5], r[A6], r[A7]};
        set_stack_pointer(c, stack_pointer(c) - 7 * 32);
        r[A2] = rd_word(c, r[A10]);
        r[A10] += 16;
        r[A2] = ld(c, (r[A2] << 5) + a.attbars);
        if (!call_cpp<begin_object>(c)) return 1;
        set_stack_pointer(c, stack_pointer(c) + 7 * 32);
        int i = 0;
        for (int reg : {A0, A1, A3, A4, A5, A6, A7}) r[reg] = keep[i++];
        r[A1] = gsp_add(c, r[A1], 8u << 16, 0);
    } while (--r[A9]);
    r[A14] = rd_word(c, a.bios_type);
    if (r[A14]) {
        // show_wres_tips (a10 still pushed): his special moves
        native::hit(wres_tips);
        if (!call_cpp<print_message>(c, {{A2, a.tips_title}})) return 1;
        r[A10] = restore_register(c);
        r[A1] = ld(c, (r[A10] << 5) + a.tips);
        r[A3] = 120;
        for (;;) {
            r[A4] = ld(c, r[A1]);
            r[A1] += 32;
            if (!r[A4]) break;
            for (int reg : {A1, A3}) {
                r[A12] -= c->fs[1];
                store_field(c, r[A12], 1, r[reg]);
            }
            if (!call_cpp<copy_rom_text>(c) || !call_cpp<setup_message>(c, {{A2, a.tips_line}})) return 1;
            wr_word(c, a.y, r[A3]);
            if (!call_cpp<print_left_buffer>(c)) return 1;
            for (int reg : {A3, A1}) {
                r[reg] = load_field(c, r[A12], 1);
                r[A12] += c->fs[1];
            }
            r[A3] = gsp_add(c, r[A3], 15, 0);
        }
        return bios_rest(c);
    }
    native::hit(bio_text);
    r[A10] = restore_register(c);
    save_register(c, r[A10]);
    r[A10] = ld(c, (r[A10] << 5) + a.bio_data);
    r[A11] = rd_word(c, r[A10]);
    r[A10] += 16;
    r[A14] = 20;
    wr_word(c, a.line_spacing, 20);
    if (!call_cpp<setup_message>(c, {{A2, a.bio_setup}})) return 1;
    wr_word(c, a.y, kBioY);
    wr_word(c, a.x, kBioCenter);
    r[A4] = ld(c, r[A10]);
    r[A10] += 32;
    if (!call_cpp<print_left_operand>(c)) return 1;
    // weight
    wr_word(c, a.y, kBioY + 50);
    wr_word(c, a.x, kBioCenter + 16);
    const auto weight = rd_word(c, r[A10]);
    r[A10] += 16;
    if (!number(c, weight) || !unit(c, a.pounds, kBioY + 54)) return 1;
    // height
    wr_word(c, a.y, kBioY + 25);
    wr_word(c, a.x, kBioCenter + 8);
    st(c, a.ascii, a.wsf14);
    const auto feet = rd_word(c, r[A10]);
    r[A10] += 16;
    if (!number(c, feet) || !unit(c, a.feet, kBioY + 29)) return 1;
    st(c, a.ascii, a.wsf14);
    r[A0] = rd_word(c, r[A10]);
    r[A10] += 16;
    if (!call_cpp<format_decimal_text>(c, {{A1, 999}}) || !call_cpp<copy_formatted_text>(c)) return 1;
    wr_word(c, a.y, kBioY + 25);
    r[A0] = rd_word(c, a.x2);
    wr_word(c, a.x, r[A0]);
    if (!call_cpp<print_left_buffer>(c) || !unit(c, a.inches, kBioY + 29)) return 1;
    // the quote
    wr_word(c, a.y, kBioY + 96 + 4);
    wr_word(c, a.x, kBioCenter + 15);
    r[A14] = 14;
    wr_word(c, a.line_spacing, 14);
    r[A4] = ld(c, r[A10]);
    r[A10] += 32;
    if (!call_cpp<print_centered_text>(c)) return 1;
    r[A10] = restore_register(c);
    return bios_rest(c);
}

// no_attr: his tune (the first two passes, music on), then the page wiped in (JSRP BLOW_0_TO_1).
int bios_rest(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, a.loops);
    gsp_sub(c, r[A0], 2, 0);
    if (static_cast<int32_t>(r[A0]) < 2) {
        if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJMUSIC}})) return 1;
        if (r[A0] == 0) {
            native::hit(tune);
            r[A10] = (r[A10] << 4) + a.tunes;
            if (!call_sound_word(c, ld(c, r[A10]))) return 1;
        }
    }
    if (!begin_attract_return(c, AttractExit::bio_dissolve)) return invalid_presentation(c);
    if (!translated_modules()) return begin_pixel_dissolve(c);
    set_program_counter(c, a.blow);
    return 1;
}
int bios_blown(gsp_t *c)
{
    finish_pixel_wipe(c);
    return nap(c, 2 * D::TSEC, "ATTRACT::NO_MUSIC.wake");
}
constexpr char kBioButtonReturn[] = "ATTRACT::NO_MUSIC.after_wait_on_butn";
constexpr char kHintButtonReturn[] = "ATTRACT::NEXT_HINT.after_wait_on_butn";

int bios_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ButtonWaitExit::bio, 6 * D::TSEC);
}
int bios_done(gsp_t *c)
{
    return finish_attract_return(c, a.tips_line, {AttractExit::bios, AttractExit::bios_tips});
}
int bios_start(gsp_t *c)
{
    c->r[A0] = named.at("__blk215#bio_mod");
    return bios_tips(c);
}

// ---- DO_HINTS: a designer's hint ----

// PUT_UP_BAR: the title bar and its shadow, juddering (JUDDER_SHADOW).
bool put_up_bar(gsp_t *c)
{
    for (bool shadow : {false, true})
        if (!call_cpp<begin_object>(c, {{A0, (shadow ? 13u : 10u) << 16}, {A1, (shadow ? 30u : 21u) << 16},
                                        {A2, shadow ? a.shadow01 : a.mvebar}, {A3, 0x1799},
                                        {A4, eq::sys::DMAWNZ}, {A5, G::CLSNEUT}, {A6, 0}, {A7, 0}}))
            return false;
    return create(c, G::FLASH_PID, a.judder);
}
// PUT_UP_TIP_NAME: the hint's name (image a2) in the bar.
bool put_up_tip_name(gsp_t *c)
{
    c->r[B0] = a.tip_pal;
    return call_cpp<begin_palette_object>(c, {{A0, 190u << 16}, {A1, 21u << 16}, {A3, 0x1800},
                                              {A4, eq::sys::DMAWNZ}, {A5, G::CLSNEUT}, {A6, 0}, {A7, 0}});
}

int hints_start(gsp_t *c)
{
    native::hit(hints);
    c->r[A8] = 18;
    c->r[A9] = 6;
    return move_screen_lines(c, {PanelExit::hints_closed});
}
int hints_closed(gsp_t *c)
{
    return begin_special_wipe(c, WipeCaller::hints);
}
int hints_page(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = 0;
    for (auto at_ : {a.halt, a.dtype, a.sky}) wr_word(c, at_, 0);
    wr_word(c, a.pageflip, 1);
    st(c, a.scrnlr, D::SCRNEND);
    st(c, a.world_x, 0);
    st(c, a.world_y, 0);
    st(c, a.bakmods, a.hstd_mod);
    if (!call_cpp<update_main_background>(c)) return 1;
    r[A1] = 0;
    st(c, a.top_left, 0);
    st(c, a.bot_right, 0);
    r[A0] = rd_word(c, a.last_hint);
    bool reset = r[A0] >> 31;
    if (!reset) {
        r[A0] = gsp_add(c, r[A0], 1, 0);
        gsp_sub(c, r[A0], kHints, 0);
        reset = static_cast<int32_t>(r[A0]) >= static_cast<int32_t>(kHints);
    }
    if (reset) {
        native::hit(hint_wrap);
        r[A0] = 0;
    }
    wr_word(c, a.last_hint, r[A0]);
    r[A12] -= c->fs[1];
    store_field(c, r[A12], 1, r[A0]);
    r[A0] = (r[A0] << 7) + a.hints;
    r[A4] = ld(c, r[A0]);
    r[A0] += 32;
    r[A5] = ld(c, r[A0]);
    r[A0] += 32;
    save_register(c, r[A5]);
    save_register(c, r[A4]);
    save_register(c, r[A0]);
    {
        const Frame f(c);
        if (!put_up_bar(c)) return 1;
    }
    r[A0] = restore_register(c);
    r[A2] = ld(c, r[A0]);
    r[A0] += 32;
    save_register(c, r[A0]);
    {
        const Frame f(c);
        if (!put_up_tip_name(c)) return 1;
    }
    r[A2] = load_field(c, r[A12], 1);
    r[A12] += c->fs[1];
    r[A2] = ld(c, (r[A2] << 5) + a.numbers);
    r[A0] = ((rd_word(c, r[A8] + D::OSIZEX) >> 1) + 200) << 16;
    r[B0] = a.tip_pal;
    if (!call_cpp<begin_palette_object>(c, {{A1, 9u << 16}, {A3, 0x1800}, {A4, eq::sys::DMAWNZ},
                                            {A5, G::CLSNEUT}, {A6, 0}, {A7, 0}}))
        return 1;
    for (auto [image, z] : {std::pair{a.mugbak, 0x17FFu}, std::pair{a.mugfrnt, 0x1801u}})
        if (!call_cpp<begin_object>(c, {{A0, 400u << 16}, {A1, 254u << 16}, {A2, image}, {A3, z},
                                        {A4, eq::sys::DMAWNZ}, {A5, G::CLSNEUT}, {A6, 0}, {A7, 0}}))
            return 1;
    r[A0] = restore_register(c);
    r[A2] = ld(c, r[A0]);
    r[A0] += 32;
    if (!call_cpp<begin_object>(c, {{A0, 400u << 16}, {A1, 254u << 16}, {A3, 0x1800}, {A4, eq::sys::DMAWNZ},
                                    {A5, G::CLSNEUT}, {A6, 0}, {A7, 0}}))
        return 1;
    // GEN_TIP_BACK_IN_HERE: the hint's title, then its lines
    if (!call_cpp<setup_message>(c, {{A2, a.setup_line1}}) || !call_cpp<colour_cycle_ruby>(c)) return 1;
    r[A4] = restore_register(c);
    if (!call_cpp<print_centered_text>(c)) return 1;
    r[A4] = restore_register(c);
    r[A12] -= c->fs[1];
    store_field(c, r[A12], 1, r[A4]);
    if (!call_cpp<setup_message>(c, {{A2, a.setup_line}})) return 1;
    r[A0] = 15;
    wr_word(c, a.line_spacing, 15);
    r[A4] = load_field(c, r[A12], 1);
    r[A12] += c->fs[1];
    r[A10] = r[A4];
    r[A9] = ld(c, r[A10]);
    r[A10] += 32;
    do {
        r[A4] = ld(c, r[A10]);
        r[A10] += 32;
        if (!call_cpp<print_centered_text>(c)) return 1;
        r[A0] = gsp_add(c, rd_word(c, a.y), 15, 0);
        wr_word(c, a.y, r[A0]);
    } while (--r[A9]);
    r[A8] = 18;
    r[A9] = 6;
    return move_screen_lines(c, {PanelExit::hints_opened});
}
int hints_opened(gsp_t *c)
{
    return nap(c, 80, "ATTRACT::NEXT_HINT.wake");
}
int hints_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ButtonWaitExit::hints, 15 * D::TSEC);
}
int hints_done(gsp_t *c)
{
    if (!call_cpp<remove_masked_processes>(c, {{A0, G::FLASH_PID}, {A1, 0xFFFFFFFFu}})) return 1;
    return finish_attract_return(c, a.after_hints_retp, {AttractExit::hints});
}

// ---- dan_test: a backdrop with bouncing balls ----

int dan_start(gsp_t *c)
{
    native::hit(dan);
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::dan);
}
int dan_wiped(gsp_t *c)
{
    c->r[A0] = 0;
    for (auto at_ : {a.halt, a.dtype, a.sky}) wr_word(c, at_, 0);
    wr_word(c, a.pageflip, 1);
    return nap(c, 2, "ATTRACT::dan_test.wake1");
}
int dan_backdrop(gsp_t *c)
{
    st(c, a.scrnlr, D::SCRNEND);
    c->r[A0] = 0;
    st(c, a.world_x, 0);
    st(c, a.world_y, 0);
    st(c, a.bakmods, a.logo_mod);
    if (!call_cpp<update_main_background>(c)) return 1;
    return nap(c, 1, "ATTRACT::dan_test.wake2");
}
int dan_balls(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = 0;
    r[A11] = 4;
    if (!create(c, G::FADE_PID, a.fade_up)) return 1;
    r[A0] = 1;
    wr_word(c, a.displayon, 1);
    if (!set_game_display_blank(c, false) || !create(c, kBallPid, a.dispatch)) return 1;
    return nap(c, 32, "ATTRACT::dan_test.wake3");
}
int dan_done(gsp_t *c)
{
    if (!call_cpp<colour_cycle_blue>(c)) return 1;
    return finish_attract_return(c, a.after_dan_retp, {AttractExit::operator_backdrop});
}

// DISPATCH (a process): 32 balls, a tick apart.
int dispatch_next(gsp_t *c)
{
    if (!create(c, kBallPid, a.one_ball)) return 1;
    return nap(c, 1, "ATTRACT::__blk334.lpx.wake");
}
int dispatch_wake(gsp_t *c)
{
    if (--c->r[A9]) return dispatch_next(c);
    return die(c, a.sucide);
}
int dispatch_start(gsp_t *c)
{
    c->r[A9] = 32;
    return dispatch_next(c);
}

uint32_t random_below(gsp_t *c, uint32_t range)
{
    return draw_zero_to(c, range);
}

// ONE_BALL (a process): a ball at random with a random velocity, bouncing off the screen's edges.
int ball_start(gsp_t *c)
{
    auto &r = c->r;
    native::hit(ball);
    r[A6] = gsp_sub(c, random_below(c, 0x80000), 0x40000, 0);
    r[A7] = gsp_sub(c, random_below(c, 0x60000), 0x30000, 0);
    r[A1] = random_below(c, 255u << 16);
    save_register(c, r[A1]);
    random_below(c, 400u << 16);
    r[A1] = restore_register(c);
    r[A2] = a.ball;
    r[A3] = rd_word(c, a.pcnt) & 0x7FFF;
    r[A4] = eq::sys::DMAWNZ;
    r[A5] = kBallId;
    if (!call_cpp<begin_world_object>(c)) return 1;
    return nap(c, 1, "ATTRACT::__blk334.lp.wake1");
}
int ball_check_y(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = ld(c, r[A8] + D::OYVEL);
    r[A0] = rd_word(c, r[A8] + D::OYPOS);
    gsp_sub(c, r[A0], 255, 0);
    if (r[A0] >= 255) {
        native::hit(bounce_y);
        r[A1] = gsp_sub(c, 0, r[A1], 0);
        st(c, r[A8] + D::OYVEL, r[A1]);
        return nap(c, 2, "ATTRACT::__blk334.xok.wake");
    }
    return nap(c, 1, "ATTRACT::__blk334.lp.wake1");
}
int ball_tick(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = ld(c, r[A8] + D::OXVEL);
    r[A0] = rd_word(c, r[A8] + D::OXPOS);
    gsp_sub(c, r[A0], 400, 0);
    if (r[A0] >= 400) {
        native::hit(bounce_x);
        r[A1] = gsp_sub(c, 0, r[A1], 0);
        st(c, r[A8] + D::OXVEL, r[A1]);
        return nap(c, 2, "ATTRACT::__blk334.lp.wake2");
    }
    return ball_check_y(c);
}
} // namespace

int finish_bio_button_wait(gsp_t *c, ButtonWaitExit exit)
{
    return exit == ButtonWaitExit::bio ? bios_done(c) : hints_done(c);
}

int finish_attract_bio_dissolve(gsp_t *c) { return bios_blown(c); }

int finish_hints_panels(gsp_t *c, bool opening) { return opening ? hints_opened(c) : hints_closed(c); }

bool register_attract_bios(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_screen_wipe(s, WipeCaller::dan, "dan_test", "ATTRACT::dan_test.after_wipeout", dan_wiped);
    bind_screen_wipe(s, WipeCaller::hints, "DO_HINTS", "ATTRACT::DO_HINTS.after_special_wipeout", hints_page);
    bind_text_render(s);
    bind_score_rows(s);
    bind_background_scene(s);
    bind_sound_port(s);
    bind_object_lists(s);
    bind_process_lists(s);
    a.prcslp = s("PRCSLP");
    a.blow = s("BLOW_0_TO_1");
    bind_button_wait(s);
    bind_button_wait_return(ButtonWaitExit::bio, s(kBioButtonReturn));
    bind_button_wait_return(ButtonWaitExit::hints, s(kHintButtonReturn));
    a.next_bio = s("next_bio");
    a.logos = s("__blk215#bio_logos");
    a.mugs = s("wrestler_mugs2");
    a.att_txt = s("ATT_TXT");
    a.att_meter = s("ATTMTR_0");
    a.attributes = s("wrestler_attributes");
    a.attbars = s("attbars");
    a.bios_type = s("bios_type");
    a.bio_data = s("__blk215#bio_data");
    a.bio_setup = s("__blk215#bio_setup1");
    a.pounds = s("__blk215#pounds");
    a.feet = s("__blk215#feet");
    a.inches = s("__blk215#inches");
    a.ascii = s("message_ascii");
    a.x = s("mess_cursx");
    a.x2 = s("mess_cursx2");
    a.y = s("mess_cursy");
    a.line_spacing = s("mess_line_spacing");
    a.wsf10 = s("wsf10_ascii");
    a.wsf14 = s("wsf14_ascii");
    a.tips_title = s("wt_title_setup");
    a.tips = s("wrestler_tips");
    a.tips_line = s("wt_line1_setup");
    a.loops = s("AMODE_LOOPS");
    a.tunes = s("__blk215#wrestler_tunes");
    a.halt = s("HALT");
    a.dtype = s("dtype");
    a.sky = s("IRQSKYE");
    a.pageflip = s("dpageflip");
    a.scrnlr = s("SCRNLR");
    a.world_x = s("WORLDTLX");
    a.world_y = s("WORLDTLY");
    a.bakmods = s("BAKMODS");
    a.hstd_mod = s("ATTRACT::hstd_mod");
    a.top_left = s("TOP_LEFT");
    a.bot_right = s("BOT_RIGHT");
    a.last_hint = s("last_hint");
    a.hints = s("WHICH_HINT");
    a.numbers = s("WHICH_22_NUM");
    a.mvebar = s("MVEBAR_R");
    a.shadow01 = s("SHADOW01");
    a.tip_pal = s("WGFS_W_P");
    a.mugbak = s("MUGBAK");
    a.mugfrnt = s("MUGFRNT");
    a.setup_line1 = s("__blk267#SETUP_LINE_1");
    a.setup_line = s("__blk267#SETUP_LINE");
    a.after_hints_retp = s("PUT_UP_TIP_NAME");
    a.logo_mod = s("logo_mod");
    a.fade_up = s("fade_up");
    a.displayon = s("DISPLAYON");
    a.dispatch = s("DISPATCH");
    a.after_dan_retp = a.dispatch;  // BALL_PID / BALL_ID are equates: DISPATCH follows the RETP
    a.one_ball = s("ONE_BALL");
    a.sucide = s("SUCIDE");
    a.ball = s("BALLD05A");
    a.pcnt = s("PCNT");
    a.judder = s("JUDDER_SHADOW");
    named["__blk215#bio_mod"] = s("__blk215#bio_mod");
    const std::pair<const char *, gsp_native_fn> hooks[] = {
        {"show_bios", bios_start},
        {"show_bios_tips", bios_tips},
        {"ATTRACT::NO_MUSIC.after_blow_0_to_1", bios_blown},
        {"ATTRACT::NO_MUSIC.wake", bios_wait},
        {kBioButtonReturn, bios_done},
        {"MAKE_UP_LOGO", [](gsp_t *c) { return make_up_logo(c) && !c->stop ? returns(c) : 1; }},
        {"PUT_UP_BAR", [](gsp_t *c) { return put_up_bar(c) && !c->stop ? returns(c) : 1; }},
        {"PUT_UP_TIP_NAME", [](gsp_t *c) { return put_up_tip_name(c) && !c->stop ? returns(c) : 1; }},
        {"DO_HINTS", hints_start},
        {"ATTRACT::DO_HINTS.after_close_screen_line", hints_closed},
        {"ATTRACT::DO_HINTS.after_special_wipeout", hints_page},
        {"ATTRACT::NEXT_HINT.after_open_screen_line", hints_opened},
        {"ATTRACT::NEXT_HINT.wake", hints_wait},
        {kHintButtonReturn, hints_done},
        {"dan_test", dan_start},
        {"ATTRACT::dan_test.after_wipeout", dan_wiped},
        {"ATTRACT::dan_test.wake1", dan_backdrop},
        {"ATTRACT::dan_test.wake2", dan_balls},
        {"ATTRACT::dan_test.wake3", dan_done},
        {"DISPATCH", dispatch_start},
        {"ATTRACT::__blk334.lpx.wake", dispatch_wake},
        {"ONE_BALL", ball_start},
        {"ATTRACT::__blk334.lp.wake1", ball_tick},
        {"ATTRACT::__blk334.lp.wake2", ball_check_y},
        {"ATTRACT::__blk334.xok.wake", [](gsp_t *c) { return nap(c, 1, "ATTRACT::__blk334.lp.wake1"); }},
    };
    for (const auto &[name, fn] : hooks) named[name] = s(name);
    if (!error.empty()) return false;
    bind_attract_return(AttractExit::bio_dissolve, at("ATTRACT::NO_MUSIC.after_blow_0_to_1"));
    for (const auto &[name, fn] : hooks)
        if (!register_native_entry(named[name], fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return true;
}
} // namespace wwf::game

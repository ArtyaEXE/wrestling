// ATTRACT.ASM: the attract mode loop (attract_mode) and its screens: the AAMA advisory, the copyright, the gameplay
// demo, the sports logo, the lava title, the general tips. Each screen is a JSRP'd process routine: the original's
// calls that wait (WIPEOUT, other screens, wait_on_butn) come back at named returns (xgen guest_call_returns).
#include "game/button_wait.h"
#include "game/audio_state.h"
#include "game/board.h"
#include "game/high_scores.h"
#include "game/screen_wipe.h"
#include "game/text_render.h"
#include "game/display.h"
#include "game/dcs_logo_state.h"
#include "game/background.h"
#include "game/palette.h"
#include "game/game.h"
#include "game/cmos.h"
#include "game/announcer_queue.h"
#include "game/progress_ladder.h"
#include "game/match_flow.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_port.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <string>
#include <unordered_map>
#include "game/vector_table.h"
#include "game/execution.h"

namespace wwf::game {
int finish_attract_bio_dissolve(gsp_t *c);
int finish_attract_credit_page(gsp_t *c);
namespace {
namespace D = eq::display;
namespace G = eq::game;

using ScreenWait = ButtonWaitExit;

struct Hook {
    const char *name;
    gsp_native_fn fn;
};

struct {
    uint32_t prcslp, sndsnd, gamstate, total_matches, loops, music_hap,
        dman, pageflip, halt, dtype, sky, scrnlr, world_x, world_y, displayon, bakmods, fade_up, fade_down,
        start_match, set_images,
        active, soundsup, round, match_cnt, rounds[2], index1, belt, ladder, current,
        num_opps, show_crd, cursy, blow, judder, mvebar,
        shadow01, rd7font, smwwf2, logo_mod, logo_list, rule_str, title_mod, cycle_lava, cyc_t,
        sparkles, glints, random_sparkle, move_back, bios_type, next_bio, nb_save, story_bgnd, remap, baklst;
    uint32_t port_mode, security_trap, set_addresses;
    uint32_t operator_font, operator_background, scale_out, gold, object_list, dips;
    uint32_t screens[16];  // the JSRP targets of the loop, see kLoop
    uint32_t aama_lines[6], copyright_lines[19], blue_grad, gen_mes, gen_table, gen_setup, blank_line;
} a;

std::unordered_map<std::string, uint32_t> named;  // the named returns and wakes, by name
uint32_t at(const char *name) { return named.at(name); }

native::Probe loop_pass("attract_mode: a pass"), loop_long("attract_mode: the long pass"),
    loop_copyright("attract_mode: copyright and AAMA"), aama("aama_message"), grad("do_the_grad_thang"),
    gameplay("show_gameplay"), gameplay_8("show_gameplay: wrestler 7 is Lex"), sounds_off("TURN_SOUNDS_OFF_IF_NEED: off"),
    copyright("show_copyright"), gen_tips("print_gen_tips"), sports("show_sports_logo"), title("show_title"),
    title2("show_title2"), lava("#cycle_lava: a palette swapped");
native::Probe score_return("score display: typed attract return");
native::Probe attract_returned("attract screen: typed return"),
              attract_return_restored("attract screen: restored return from snapshot");

int enter_attract_screen(gsp_t *c, uint32_t target, AttractExit exit)
{
    if (!begin_attract_return(c, exit)) return invalid_presentation(c);
    set_program_counter(c, target);
    return 1;
}
int nap(gsp_t *c, uint32_t ticks, const char *wake)
{
    return sleep(c, a.prcslp, ticks, at(wake));
}
uint32_t ld(gsp_t *c, uint32_t at_) { return load_field(c, at_, 1); }
void st(gsp_t *c, uint32_t at_, uint32_t v) { store_field(c, at_, 1, v); }

bool kill_class(gsp_t *c, uint32_t pid)
{
    return call_cpp<remove_process_class>(c, {{A0, pid}});
}

// The 2D screen set up: no halt, 2D, no sky, page flipping (on or off).
void screen_2d(gsp_t *c, bool flip)
{
    c->r[A0] = 0;
    wr_word(c, a.halt, 0);
    wr_word(c, a.dtype, 0);
    wr_word(c, a.sky, 0);
    wr_word(c, a.pageflip, flip);
    c->r[A0] = flip;
}
void screen_origin(gsp_t *c)
{
    st(c, a.scrnlr, D::SCRNEND);
    c->r[A0] = 0;
    st(c, a.world_x, 0);
    st(c, a.world_y, 0);
}

// JSRP STRCNRMO_2: string a8 centred at [y,x] a9 in font a11 (a6 its colour, a10 spacing), at once.
bool centred(gsp_t *c, uint32_t string, uint32_t y, uint32_t x)
{
    c->r[A0] = 0;
    c->r[A8] = string;
    c->r[A9] = (y << 16) | x;
    return centred_string_now(c, false);
}

bool fade(gsp_t *c, bool up)
{
    c->r[A10] = 0;
    c->r[A11] = up ? 8 : 16;
    return create(c, G::FADE_PID, up ? a.fade_up : a.fade_down);
}

// ATTRACT.ASM octopus_page. The current OCTOBTN step survives each poll.
struct {
    uint32_t switches, switches2, attract, diagnostic, hidden, suicide, after_match, after_timeout;
} secret;
constexpr std::array<uint32_t, 6> secret_masks = {
    0xfffeffff, 0xffffffdf, 0xffffffbf, 0xffffffef, 0xffffffdf, 0xfffdffff
};
native::Probe secret_steps[] = {
    native::Probe("octopus buttons: accepted step 1"), native::Probe("octopus buttons: accepted step 2"),
    native::Probe("octopus buttons: accepted step 3"), native::Probe("octopus buttons: accepted step 4"),
    native::Probe("octopus buttons: accepted step 5"), native::Probe("octopus buttons: accepted step 6"),
};
static_assert(std::size(secret_steps) == secret_masks.size());
native::Probe secret_last_timeout("octopus buttons: final step timed out");

int finish_secret_poll(gsp_t *c, uint32_t following)
{
    return finish_attract_return(c, following, {AttractExit::secret_first, AttractExit::secret_second,
        AttractExit::secret_third, AttractExit::secret_fourth, AttractExit::secret_fifth, AttractExit::secret_sixth});
}

int poll_secret(gsp_t *c)
{
    const auto low = native::in_word(c, native::kInSwitch, rd_long(c, secret.switches));
    const auto high = native::in_word(c, native::kInSwitch2, rd_long(c, secret.switches2));
    c->r[A1] = gsp_rl(c, gsp_sext(high, 16), 16);
    c->r[A0] = gsp_sext(low, 16) & c->r[A1];
    gsp_sub(c, c->r[A8], c->r[A0], 0);
    if (c->r[A8] != c->r[A0]) return nap(c, 1, "ATTRACT::__blk312.wait_but.wake");
    c->c = 0;
    return finish_secret_poll(c, secret.after_match);
}

int wait_secret_button(gsp_t *c, unsigned step)
{
    c->r[A8] = secret_masks[step];
    c->r[A9] = D::TSEC / 3;
    const auto exit = static_cast<AttractExit>(static_cast<unsigned>(AttractExit::secret_first) + step);
    if (!begin_attract_return(c, exit)) return invalid_presentation(c);
    return poll_secret(c);
}

int start_sequence(gsp_t *c)
{
    if (static_cast<int32_t>(c->r[A10]) < 0) {
        set_program_counter(c, secret.attract);
        return 1;
    }
    return wait_secret_button(c, 0);
}

template<unsigned Step>
int next_secret_button(gsp_t *c)
{
    // finish_attract_return leaves the wake it was told to resume at in A7: the countdown wakes at
    // __blk312#gotit, a matched press at __blk312#mk_a0. That value is the step's explicit answer.
    if (c->r[A7] == secret.after_timeout) {
        if constexpr (Step == secret_masks.size()) native::hit(secret_last_timeout);
        return start_sequence(c);
    }
    native::hit(secret_steps[Step - 1]);
    if constexpr (Step < secret_masks.size()) return wait_secret_button(c, Step);
    c->r[A14] = secret.diagnostic;
    set_result_flags(c, c->r[A14]);
    set_process_id(c, c->r[A13], c->r[A14]);
    set_program_counter(c, secret.hidden);
    return 1;
}

int secret_tick(gsp_t *c)
{
    c->r[A10] = gsp_sub(c, c->r[A10], 1, 0);
    if (--c->r[A9]) return poll_secret(c);
    c->c = 1;
    return finish_secret_poll(c, secret.after_timeout);
}

// ---- attract_mode ----

// The loop's JSRPs in order (after each, the next): kLoop[i] the screen, kBack[i] its named return.
const char *const kBack[] = {
    "ATTRACT::#no_bleedin_announcer.after_show_hstd", "ATTRACT::#no_bleedin_announcer.after_dcs_logo",
    "ATTRACT::#no_bleedin_announcer.after_show_sports_logo", "ATTRACT::#no_bleedin_announcer.after_show_gameplay.1",
    "ATTRACT::#no_bleedin_announcer.after_creditscreen.1", "ATTRACT::#no_bleedin_announcer.after_show_title",
    "ATTRACT::#no_bleedin_announcer.after_show_gameplay.2", "ATTRACT::#no_bleedin_announcer.after_creditscreen.2",
    "ATTRACT::#no_bleedin_announcer.after_do_hints", "ATTRACT::#no_bleedin_announcer.after_show_gen_tips",
    "ATTRACT::#no_bleedin_announcer.after_show_bios"};
const char *const kTargets[] = {"show_hstd", "DCS_LOGO", "show_sports_logo", "show_gameplay", "creditscreen",
                                "show_title", "show_gameplay", "creditscreen", "DO_HINTS", "show_gen_tips",
                                "show_bios", "show_bios_tips", "show_operatormsg", "show_time_date", "show_copyright",
                                "aama_message"};

int loop_step(gsp_t *c, unsigned i)
{
    if (i == 0) {
        if (!begin_nested_screen(c, NestedScreenExit::score_attract)) return 1;
        set_program_counter(c, a.screens[0]);
        return start_score_attract(c);
    }
    const auto exit = static_cast<AttractExit>(i - 1);
    if (!begin_attract_return(c, exit)) return invalid_presentation(c);
    if (i == 1 && try_start_dcs_logo(c)) return 1;
    set_program_counter(c, a.screens[i]);
    return 1;
}
template <unsigned I>
int loop_next(gsp_t *c)
{
    return loop_step(c, I + 1);
}

int loop_top(gsp_t *c)
{
    native::hit(loop_pass);
    return loop_step(c, 0);
}

int attract_start(gsp_t *c)
{
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::attract);
}
int attract_wiped(gsp_t *c)
{
    return nap(c, 8, "ATTRACT::attract_mode.wake");
}
int attract_ready(gsp_t *c)
{
    auto &r = c->r;
    if (!call_sound_word(c, 0)) return 1;
    r[A14] = G::INAMODE;
    wr_word(c, a.gamstate, r[A14]);
    r[A0] = 0;
    wr_word(c, a.total_matches, 0);
    wr_word(c, a.loops, 0);
    wr_word(c, a.music_hap, 0);
    r[A0] = 1;
    wr_word(c, a.pageflip, 1);
    if (!set_game_display_blank(c, false)) return 1;
    return loop_top(c);
}
// After show_bios: the story tips of the bio before (bios_type 1), then the operator's message.
int after_bios(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = 1;
    wr_word(c, a.bios_type, 1);
    r[A14] = rd_word(c, a.next_bio);
    wr_word(c, a.nb_save, r[A14]);
    r[A14] = gsp_sub(c, r[A14], 1, 0) & 7;
    c->z = r[A14] == 0;
    wr_word(c, a.next_bio, r[A14]);
    r[A0] = a.story_bgnd;
    return enter_attract_screen(c, a.screens[11], AttractExit::bios_tips);
}
int after_bio_tips(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = 0;
    wr_word(c, a.bios_type, 0);
    r[A14] = rd_word(c, a.nb_save);
    wr_word(c, a.nb_save, r[A14]);  // (sic: the original stores nb_save back into itself)
    return enter_attract_screen(c, a.screens[12], AttractExit::operator_message);
}
bool rotate_board_ports(gsp_t *c)
{
    if (c->trace || c->block_profile || gsp_irq_ready(c) || find_native(a.remap) ||
        find_native(a.security_trap) || find_native(a.set_addresses) ||
        trap_target(c, 3) != a.security_trap)
        return call(c, a.remap);
    auto &mode = c->r[A0];
    mode = gsp_add(c, rd_long(c, a.port_mode), 1, 0);
    gsp_sub(c, mode, 5, 0);
    if (static_cast<int32_t>(mode) >= 5) mode = 0;
    wr_long(c, a.port_mode, mode);
    c->z = 1;  // CLR A1 before the original trap saved its status.
    c->r[A1] = a.set_addresses;
    if (mode >= 5 || set_io_map(*machine::machine_of(c), mode)) return true;
    fault(c, a.remap, "missing I/O map bindings");
    return false;
}

int after_operator(gsp_t *c)
{
    auto &r = c->r;
    if (!rotate_board_ports(c)) return 1;
    r[A0] = gsp_add(c, rd_word(c, a.loops), 1, 0);
    wr_word(c, a.loops, r[A0]);
    if (r[A0] & 1) return loop_top(c);
    native::hit(loop_long);
    return enter_attract_screen(c, a.screens[4], AttractExit::credits_long);
}
int after_time_date(gsp_t *c);

// The reference build can display the cabinet clock when the original DIP enables it.
int after_credits3(gsp_t *c)
{
    constexpr uint32_t kClockDip = 1u << 3;  // READ_DIP reverses the bits in each byte; DPTDON_B is 4.
    if (!translated_modules() || (native::in_word(c, native::kInDip, ld(c, a.dips)) & kClockDip)) return after_time_date(c);
    push_process_return(c, at("ATTRACT::#no_bleedin_announcer.after_show_time_date"));
    set_program_counter(c, a.screens[13]);
    return 1;
}
int after_time_date(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, a.loops) & 7;
    c->z = r[A0] == 0;
    if (r[A0]) return loop_top(c);
    native::hit(loop_copyright);
    return enter_attract_screen(c, a.screens[14], AttractExit::copyright);
}

constexpr unsigned kMessageLines = 3, kLineChars = 26;
constexpr uint32_t kMessageAddress = eq::link::ADJUSTORG + (eq::audit::LAST_ADJUST + 1) * eq::link::ADJ_SIZE;
constexpr uint32_t kLineSize = kLineChars * eq::link::C_BYTE_SIZE;

int finish_operator_message(gsp_t *c)
{
    return finish_attract_return(c, a.operator_font, {AttractExit::operator_message});
}

int show_operator_message(gsp_t *c)
{
    if (!call_cpp<select_adjustment_page>(c)) return 1;
    auto &r = c->r;
    r[A7] = kMessageAddress;
    for (r[A2] = kMessageLines; r[A2]; --r[A2]) {
        { const Frame read(c); read_cmos(c, CmosSize::byte, true); }
        if (c->r[A0] != 0) return enter_attract_screen(c, a.operator_background, AttractExit::operator_backdrop);
        r[A7] = gsp_add(c, r[A7], kLineSize, 0);
    }
    return finish_operator_message(c);
}

int draw_operator_message(gsp_t *c)
{
    auto &r = c->r;
    const auto buffer = r[A13] + eq::mproc::PDATA;
    for (unsigned line = 0; line < kMessageLines; ++line) {
        if (!call_cpp<select_adjustment_page>(c)) return 1;
        r[A7] = kMessageAddress + line * kLineSize;
        auto out = buffer;
        for (unsigned ch = 0; ch < kLineChars; ++ch) {
            { const Frame read(c); read_cmos(c, CmosSize::byte, true); }
            write_raw(c, out, 8, r[A0]);
            out += 8;
            if (!r[A0]) break;
        }
        if (r[A0]) write_raw(c, out, 8, 0);
        r[A6] = load_palette_color(c, a.gold);
        r[A8] = buffer;
        r[A9] = ((50 + 45 * line) << 16) | 200;
        r[A10] = 1;
        r[A11] = a.operator_font;
        r[A0] = 0;
        if (!centred_string_now(c, true)) return 1;
        for (auto object = ld(c, a.object_list); object; object = ld(c, object)) {
            if (!ld(c, object + D::ODATA_p)) st(c, object + D::ODATA_p, 0x03200320u);
        }
    }
    r[A2] = 0;
    return nap(c, 120, "ATTRACT::__blk52.nxt.wake");
}

int operator_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::operator_message, 6 * D::TSEC);
}

int operator_scale(gsp_t *c)
{
    return enter_attract_screen(c, a.scale_out, AttractExit::operator_scale);
}

int operator_wipe(gsp_t *c) { return begin_screen_wipe(c, WipeCaller::operator_message); }
int after_copyright(gsp_t *c)
{
    return enter_attract_screen(c, a.screens[15], AttractExit::aama);
}
int after_aama(gsp_t *c)
{
    c->r[A0] = 0;
    wr_word(c, a.loops, 0);
    write_audio_word(c, a.soundsup, &audio::Commentary::suppressed, 0);
    return loop_top(c);
}

// ---- aama_message ----

int aama_start(gsp_t *c)
{
    native::hit(aama);
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::aama);
}
int aama_wiped(gsp_t *c)
{
    screen_2d(c, false);
    return nap(c, 2, "ATTRACT::aama_message.wake1");
}
int aama_grad(gsp_t *c)
{
    screen_origin(c);
    c->r[A0] = a.blue_grad;
    return enter_attract_screen(c, at("do_the_grad_thang"), AttractExit::aama_gradient);
}
int aama_text(gsp_t *c)
{
    auto &r = c->r;
    struct Line { uint32_t colour, y, x; };
    const Line lines[] = {{0x11110000u, 54 + 60 - 20, 200}, {0x11110000u, 54 + 60, 0xB1}, {0x06060000u, 54 + 60, 0x104},
                          {0x11110000u, 54 + 71, 200}, {0x11110000u, 54 + 82, 200}, {0x11110000u, 54 + 93, 200}};
    for (int i = 0; i < 6; ++i) {
        r[A6] = lines[i].colour;
        if (i == 0) {
            r[A10] = 1;
            r[A11] = a.rd7font;
        }
        if (!centred(c, a.aama_lines[i], lines[i].y, lines[i].x)) return 1;
    }
    if (!fade(c, true)) return 1;
    r[A0] = 1;
    wr_word(c, a.displayon, 1);
    return nap(c, 2, "ATTRACT::aama_message.wake2");
}
int aama_shown(gsp_t *c)
{
    if (!set_game_display_blank(c, false)) return 1;
    return nap(c, 20, "ATTRACT::aama_message.wake3");
}
int aama_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::aama, 4 * D::TSEC);
}
int aama_done(gsp_t *c)
{
    return finish_attract_return(c, a.aama_lines[0], {AttractExit::aama});
}

// ---- do_the_grad_thang (JSRP, a0 the palette): a gradient of 63 manual DMA bars ----

int grad_start(gsp_t *c)
{
    native::hit(grad);
    load_game_palette(c, c->r[A0]);
    return nap(c, 2, "ATTRACT::do_the_grad_thang.wake");
}
int grad_draw(gsp_t *c)
{
    auto &r = c->r;
    r[A3] = 0;
    r[A1] = 0x00000101u;
    for (int half = 0; half < 2; ++half) {
        if (half) r[A3] = gsp_add(c, r[A3], 0x00840000u, 0);
        for (r[A10] = half ? 32 : 31; r[A10]; --r[A10]) {
            r[A2] = 0x00020190u;
            r[A4] = 0x2000000u;
            r[A5] = 0x800Cu;
            queue_unscaled_draw(c);
            r[A1] = half ? gsp_sub(c, r[A1], 0x01010000u, 0) : gsp_add(c, r[A1], 0x01010000u, 0);
            r[A3] = gsp_add(c, r[A3], 0x00020000u, 0);
        }
    }
    return nap(c, 4, "ATTRACT::loop2.wake");
}
int grad_done(gsp_t *c)
{
    return finish_attract_return(c, a.dman, {AttractExit::aama_gradient});
}

// ---- show_gameplay: a match between drones, frozen after 10 seconds or a button ----

// TURN_SOUNDS_OFF_IF_NEED: the attract music off unless the adjustment allows it (only the first two passes).
bool sounds_check(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJMUSIC}})) return false;
    if (r[A0] == 0) {
        r[A0] = rd_word(c, a.loops);
        gsp_sub(c, r[A0], 2, 0);
        if (static_cast<int32_t>(r[A0]) < 2) return true;
    }
    native::hit(sounds_off);
    r[A0] = 2;
    write_audio_word(c, a.soundsup, &audio::Commentary::suppressed, 2);
    return true;
}

int gameplay_start(gsp_t *c)
{
    auto &r = c->r;
    native::hit(gameplay);
    r[A0] = 1;
    for (auto at_ : {a.round, a.match_cnt, a.rounds[0], a.rounds[1]}) wr_word(c, at_, 1);
    r[A0] = 7;
    draw_zero_to(c, r[A0]);
    if (r[A0] == 7) {
        native::hit(gameplay_8);
        r[A0] = 8;
    }
    wr_word(c, a.index1, r[A0]);
    r[A14] = 0;
    wr_word(c, a.belt, 0);
    if (!call_cpp<init_ladder_table>(c)) return 1;
    r[A0] = 5;
    draw_zero_to(c, r[A0]);
    r[A0] = gsp_add(c, (gsp_add(c, r[A0], 1, 0) << 5), a.ladder, 0);
    st(c, a.current, r[A0]);
    r[A14] = ld(c, r[A0]) >> 24;
    wr_word(c, a.num_opps, r[A14]);
    {
        const Frame f(c);
        if (!sounds_check(c)) return 1;
    }
    return move_ladder_doors(c, {PanelExit::gameplay_doors_closed});
}
int gameplay_closed(gsp_t *c)
{
    return begin_special_wipe(c, WipeCaller::gameplay);
}
int gameplay_wiped(gsp_t *c)
{
    c->r[A0] = 1;
    wr_word(c, a.show_crd, 1);
    {
        const Frame f(c);
        if (!sounds_check(c)) return 1;
    }
    if (!create(c, G::AMODE_GAMEPLAY_PID, a.start_match) || !call_cpp<maybe_announce_tough_enough>(c)) return 1;
    return nap(c, 3 * 60, "ATTRACT::__blk39.bug.wake");
}
int gameplay_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::gameplay, 10 * D::TSEC);
}
int gameplay_freeze(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = 1;
    wr_word(c, a.halt, 1);
    if (!create(c, 0, a.set_images)) return 1;
    r[A3] = a.active;
    for (;;) {
        r[A3] = ld(c, r[A3]);
        if (!r[A3]) break;
        r[A0] = process_wake_address(c, r[A3], c->fs[1]);
        if (r[A0] == a.set_images) continue;
        r[A14] = gsp_add(c, process_ticks(c, r[A3]), 3 * 60, 0);
        set_process_ticks(c, r[A3], r[A14]);
    }
    return nap(c, 60, "ATTRACT::__blk39.x.wake1");
}
int gameplay_fade(gsp_t *c)
{
    if (!fade(c, false)) return 1;
    return nap(c, 32, "ATTRACT::__blk39.x.wake2");
}
int gameplay_done(gsp_t *c)
{
    if (!set_game_display_blank(c, true)) return 1;
    c->r[A0] = 0;
    wr_word(c, a.show_crd, 0);
    if (!call_cpp<silence_demo_sound>(c)) return 1;
    return finish_attract_return(c, at("TURN_SOUNDS_OFF_IF_NEED"), {AttractExit::gameplay_first, AttractExit::gameplay_second});
}

// ---- show_copyright: two pages of credits ----

int copyright_start(gsp_t *c)
{
    native::hit(copyright);
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::copyright);
}
int copyright_wiped(gsp_t *c)
{
    c->r[A0] = 0;
    wr_word(c, a.dtype, 0);
    c->r[A0] = 1;
    wr_word(c, a.pageflip, 1);
    screen_origin(c);
    wr_word(c, a.sky, 0);
    return nap(c, 2, "ATTRACT::show_copyright.wake1");
}
bool copyright_page(gsp_t *c, int first, int count)
{
    auto &r = c->r;
    r[A6] = 0x11110000u;
    for (int i = 0; i < count; ++i) {
        r[A10] = 1;
        r[A11] = a.rd7font;
        if (!centred(c, a.copyright_lines[first + i], 50 + 60 + 12 * i, 200)) return false;
    }
    return true;
}
int copyright_first(gsp_t *c)
{
    auto &r = c->r;
    if (!copyright_page(c, 0, 9)) return 1;
    if (!call_cpp<begin_object>(c, {{A0, 200u << 16}, {A1, (0x4Bu - 10) << 16}, {A2, a.smwwf2}, {A3, 20000},
                                    {A4, eq::sys::DMAWNZ | D::M_NOCOLL}, {A5, G::CLSDEAD}, {A6, 0}, {A7, 0}}) ||
        !fade(c, true))
        return 1;
    r[A0] = 1;
    wr_word(c, a.displayon, 1);
    return nap(c, 2, "ATTRACT::show_copyright.wake2");
}
int copyright_shown(gsp_t *c)
{
    if (!set_game_display_blank(c, false)) return 1;
    return nap(c, 20, "ATTRACT::show_copyright.wake3");
}
int copyright_wait1(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::copyright_first, 3 * D::TSEC);
}
int copyright_second(gsp_t *c)
{
    c->r[A0] = G::CLSNEUT | G::TYPTEXT | G::SUBTXT;
    {
        const Frame f(c);
        delete_objects_by_id(c, c->r[A0]);
    }
    if (!copyright_page(c, 9, 10)) return 1;
    return nap(c, 20, "ATTRACT::show_copyright.wake4");
}
int copyright_wait2(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::copyright_second, 3 * D::TSEC);
}
int copyright_done(gsp_t *c)
{
    return finish_attract_return(c, a.copyright_lines[0], {AttractExit::copyright});
}

// ---- print_gen_tips (JSRP): the title, its bar and shadow, the tips ----

int gen_tips_print(gsp_t *c)
{
    auto &r = c->r;
    native::hit(gen_tips);
    if (!call_cpp<print_message>(c, {{A2, a.gen_mes}})) return 1;
    for (bool shadow : {false, true})
        if (!call_cpp<begin_object>(c, {{A0, (shadow ? 13u : 10u) << 16}, {A1, (shadow ? 30u : 21u) << 16},
                                        {A2, shadow ? a.shadow01 : a.mvebar}, {A3, 0x1799},
                                        {A4, eq::sys::DMAWNZ}, {A5, G::CLSNEUT}, {A6, 0}, {A7, 0}}))
            return 1;
    if (!create(c, G::FLASH_PID, a.judder)) return 1;
    r[A1] = a.gen_table;
    r[A3] = 60;
    for (;;) {
        r[A4] = ld(c, r[A1]);
        r[A1] += 32;
        if (!r[A4]) break;
        for (int reg : {A1, A3}) {
            r[A12] -= c->fs[1];
            store_field(c, r[A12], 1, r[reg]);
        }
        if (!call_cpp<copy_rom_text>(c) || !call_cpp<setup_message>(c, {{A2, a.gen_setup}})) return 1;
        wr_word(c, a.cursy, r[A3]);
        if (!call_cpp<print_centered_buffer>(c)) return 1;
        for (int reg : {A3, A1}) {
            r[reg] = load_field(c, r[A12], 1);
            r[A12] += c->fs[1];
        }
        r[A3] = gsp_add(c, r[A3], 15, 0);
    }
    if (!call_cpp<colour_cycle_blue>(c)) return 1;
    return finish_attract_return(c, a.gen_setup, {AttractExit::tips_print});
}

// ---- show_gen_tips (JSRP): the tips wiped in by pixels ----

int gen_tips_start(gsp_t *c)
{
    if (!call_cpp<prepare_pixel_wipe>(c, {{A0, named.at("hstd_mod")}})) return 1;
    return enter_attract_screen(c, at("print_gen_tips"), AttractExit::tips_print);
}
int gen_tips_printed(gsp_t *c)
{
    return nap(c, 1, "ATTRACT::show_gen_tips.wake1");
}
int gen_tips_blow(gsp_t *c)
{
    return enter_attract_screen(c, a.blow, AttractExit::tips_dissolve);
}
int gen_tips_blown(gsp_t *c)
{
    finish_pixel_wipe(c);
    return nap(c, D::TSEC, "ATTRACT::show_gen_tips.wake2");
}
int gen_tips_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::tips, 10 * D::TSEC);
}
int gen_tips_done(gsp_t *c)
{
    if (!kill_class(c, G::FLASH_PID) || !kill_class(c, G::CYCPID)) return 1;
    return finish_attract_return(c, a.screens[0], {AttractExit::tips});
}

// ---- show_sports_logo ----

// LOGO_CREATLOOP: the logo's pieces (list a9) at a0 / a1 (PUSH a0,a1,a3-a7 around each BEGINOBJ).
bool logo_pieces(gsp_t *c)
{
    auto &r = c->r;
    do {
        uint32_t keep[] = {r[A0], r[A1], r[A3], r[A4], r[A5], r[A6], r[A7]};
        set_stack_pointer(c, stack_pointer(c) - 7 * 32);
        if (!call_cpp<begin_object>(c)) return false;
        set_stack_pointer(c, stack_pointer(c) + 7 * 32);
        int i = 0;
        for (int reg : {A0, A1, A3, A4, A5, A6, A7}) r[reg] = keep[i++];
        r[A2] = ld(c, r[A9]);
        r[A9] += 32;
    } while (r[A2]);
    return true;
}

int sports_start(gsp_t *c)
{
    native::hit(sports);
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::sports);
}
int sports_wiped(gsp_t *c)
{
    screen_2d(c, true);
    return nap(c, 2, "ATTRACT::show_sports_logo.wake1");
}
int sports_build(gsp_t *c)
{
    auto &r = c->r;
    screen_origin(c);
    st(c, a.bakmods, a.logo_mod);
    if (!call_cpp<update_main_background>(c) || !call_cpp<print_message>(c, {{A2, a.rule_str}})) return 1;
    r[A9] = a.logo_list;
    r[A0] = 200u << 16;
    r[A1] = 118u << 16;
    r[A2] = ld(c, r[A9]);
    r[A9] += 32;
    r[A3] = 1000;
    r[A4] = eq::sys::DMAWNZ | D::M_SCRNREL;
    r[A5] = G::CLSNEUT;
    r[A6] = r[A7] = 0;
    {
        const Frame f(c);
        if (!logo_pieces(c)) return 1;
    }
    return nap(c, 1, "ATTRACT::show_sports_logo.wake2");
}
int sports_fade(gsp_t *c)
{
    if (!fade(c, true)) return 1;
    c->r[A0] = 1;
    wr_word(c, a.displayon, 1);
    if (!set_game_display_blank(c, false)) return 1;
    return nap(c, 32, "ATTRACT::show_sports_logo.wake3");
}
int sports_move(gsp_t *c)
{
    if (!create(c, G::WATER_PID, a.move_back)) return 1;
    return nap(c, D::TSEC / 2, "ATTRACT::show_sports_logo.wake4");
}
int sports_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::sports_logo, 8 * D::TSEC);
}
int sports_done(gsp_t *c)
{
    if (!call_cpp<remove_masked_processes>(c, {{A0, G::WATER_PID}, {A1, 0xFFFFFFFFu}})) return 1;
    return finish_attract_return(c, at("LOGO_CREATLOOP"), {AttractExit::sports});
}

// ---- show_title / show_title2: the lava title ----

int title_start(gsp_t *c)
{
    native::hit(title);
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::title);
}
int title_wiped(gsp_t *c)
{
    screen_2d(c, true);
    return nap(c, 2, "ATTRACT::show_title.wake1");
}
int title_build(gsp_t *c)
{
    screen_origin(c);
    st(c, a.bakmods, a.title_mod);
    if (!call_cpp<update_main_background>(c)) return 1;
    return nap(c, 2, "ATTRACT::show_title.wake2");
}
int title_shown(gsp_t *c)
{
    auto &r = c->r;
    if (!set_game_display_blank(c, false) || !create(c, G::CYCPID, a.cycle_lava)) return 1;
    r[A8] = (102u << 16) | 7;
    r[A10] = a.sparkles;
    r[A9] = 4;
    if (!create(c, G::FLASH_PID, a.glints) || !create(c, G::ATTRACT_ANIMPID, a.random_sparkle)) return 1;
    return nap(c, D::TSEC / 2, "ATTRACT::show_title.wake3");
}
int title_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::title, 10 * D::TSEC);
}
int title_done(gsp_t *c)
{
    if (!kill_class(c, G::CYCPID) || !kill_class(c, G::FLASH_PID) || !kill_class(c, G::ATTRACT_ANIMPID)) return 1;
    return finish_attract_return(c, at("show_title2"), {AttractExit::title});
}

int title2_start(gsp_t *c)
{
    native::hit(title2);
    if (!create(c, G::CYCPID, a.cycle_lava)) return 1;
    return nap(c, D::TSEC / 2, "ATTRACT::show_title2.wake1");
}
int title2_wait(gsp_t *c)
{
    return start_attract_button_wait(c, ScreenWait::title_alternate, 8 * D::TSEC);
}
int title2_fade(gsp_t *c)
{
    if (!kill_class(c, G::CYCPID) || !fade(c, false)) return 1;
    return nap(c, D::TSEC, "ATTRACT::show_title2.wake2");
}
int title2_done(gsp_t *c)
{
    if (!set_game_display_blank(c, true)) return 1;
    return finish_attract_return(c, a.title_mod, {AttractExit::title});
}

// #cycle_lava (a process): the background's lava palettes stepped every 5 ticks through #cyc_t.
int lava_step(gsp_t *c)
{
    auto &r = c->r;
    for (;;) {
        r[A0] = ld(c, r[A9]);
        r[A9] += 32;
        r[A8] = load_palette_color(c, r[A0]);
        r[A0] = ld(c, r[A9]);
        if (r[A0]) break;
        r[A9] = a.cyc_t;
    }
    r[A11] = load_palette_color(c, r[A0]);
    r[A14] = a.baklst;
    for (;;) {
        r[A14] = ld(c, r[A14]);
        if (!r[A14]) break;
        r[A2] = rd_word(c, r[A14] + D::OPAL);
        if (r[A2] != r[A8]) continue;
        native::hit(lava);
        wr_word(c, r[A14] + D::OPAL, r[A11]);
    }
    return nap(c, 5, "ATTRACT::__blk197.x.wake");
}
int lava_start(gsp_t *c)
{
    c->r[A9] = a.cyc_t;
    return lava_step(c);
}
int secret_wiped(gsp_t *c) { return nap(c, 8, "ATTRACT::octopus_page.wake"); }
struct ButtonReturn {
    const char *name;
    gsp_native_fn resume;
};
const ButtonReturn button_returns[] = {
    {"ATTRACT::__blk52#nxt.after_wait_on_butn", operator_scale},
    {"ATTRACT::aama_message.after_wait_on_butn", aama_done},
    {"ATTRACT::__blk39#bug.after_wait_on_butn", gameplay_freeze},
    {"ATTRACT::show_copyright.after_wait_on_butn.1", copyright_second},
    {"ATTRACT::show_copyright.after_wait_on_butn.2", copyright_done},
    {"ATTRACT::show_gen_tips.after_wait_on_butn", gen_tips_done},
    {"ATTRACT::show_sports_logo.after_wait_on_butn", sports_done},
    {"ATTRACT::show_title.after_wait_on_butn", title_done},
    {"ATTRACT::show_title2.after_wait_on_butn", title2_fade},
};
static_assert(std::size(button_returns) == static_cast<unsigned>(ScreenWait::title_alternate) + 1);

const Hook attract_finishes[] = {
    {kBack[1], loop_next<1>}, {kBack[2], loop_next<2>}, {kBack[3], loop_next<3>},
    {kBack[4], loop_next<4>}, {kBack[5], loop_next<5>}, {kBack[6], loop_next<6>},
    {kBack[7], loop_next<7>}, {kBack[8], loop_next<8>}, {kBack[9], loop_next<9>}, {kBack[10], after_bios},
    {"ATTRACT::#no_bleedin_announcer.after_show_bios_tips", after_bio_tips},
    {"ATTRACT::#no_bleedin_announcer.after_show_operatormsg", after_operator},
    {"ATTRACT::#no_bleedin_announcer.after_creditscreen.3", after_credits3},
    {"ATTRACT::#no_bleedin_announcer.after_show_copyright", after_copyright},
    {"ATTRACT::#no_bleedin_announcer.after_aama_message", after_aama},
    {"ATTRACT::__blk52#msg.after_dan_test", draw_operator_message},
    {"ATTRACT::__blk52#nxt.after_scrn_scaleout", operator_wipe},
    {"ATTRACT::aama_message.after_do_the_grad_thang", aama_text},
    {"ATTRACT::show_gen_tips.after_print_gen_tips", gen_tips_printed},
    {"ATTRACT::show_gen_tips.after_blow_0_to_1", gen_tips_blown},
    {"ATTRACT::NO_MUSIC.after_blow_0_to_1", finish_attract_bio_dissolve},
    {"ATTRACT::creditscreen.after_crd_scrn2", finish_attract_credit_page},
    {"ATTRACT::__blk312#octo_init.after___blk312#wait_but.1", next_secret_button<1>},
    {"ATTRACT::__blk312#octo_init.after___blk312#wait_but.2", next_secret_button<2>},
    {"ATTRACT::__blk312#octo_init.after___blk312#wait_but.3", next_secret_button<3>},
    {"ATTRACT::__blk312#octo_init.after___blk312#wait_but.4", next_secret_button<4>},
    {"ATTRACT::__blk312#octo_init.after___blk312#wait_but.5", next_secret_button<5>},
    {"ATTRACT::__blk312#octo_init.after___blk312#wait_but.6", next_secret_button<6>},
};
static_assert(std::size(attract_finishes) == static_cast<unsigned>(AttractExit::score_intercontinental));
} // namespace

int finish_hidden_backdrop(gsp_t *c)
{
    if (!set_game_display_blank(c, false)) return 1;
    c->r[A10] = 10 * D::TSEC;
    return start_sequence(c);
}

int enter_attract_mode(gsp_t *c)
{
    const auto *entry = find_native_entry(program_counter(c));
    return entry && entry->fn == attract_start ? attract_start(c) : 1;
}

int finish_gameplay_panels(gsp_t *c) { return gameplay_closed(c); }

int resume_attract_after_scores(gsp_t *c)
{
    native::hit(score_return);
    return loop_next<0>(c);
}

int finish_attract_return(gsp_t *c, uint32_t following, std::initializer_list<AttractExit> allowed)
{
    if (translated_modules()) return resume_original_process(c, restore_process_word(c), following);
    const auto next = take_attract_return(c);
    const bool score_page = next.exit && *next.exit >= AttractExit::score_intercontinental;
    if ((c->trace || c->block_profile) && !score_page) {
        const auto address = next.exit ? legacy_attract_return(*next.exit) : next.legacy;
        if (address) return resume_original_process(c, address, following);
    }
    if (!next.exit) {
        // Numeric effect entries can be run in isolation with a terminal caller.
        if (next.legacy == kGspBack || (next.legacy && next.legacy == secret.suicide))
            return resume_original_process(c, next.legacy, following);
        return invalid_presentation(c);
    }
    if (std::find(allowed.begin(), allowed.end(), *next.exit) == allowed.end()) return invalid_presentation(c);
    native::hit(attract_returned);
    if (next.legacy) native::hit(attract_return_restored);
    c->r[A7] = following;
    const auto index = static_cast<unsigned>(*next.exit);
    if (score_page) return finish_score_dissolve(c, *next.exit);
    return attract_finishes[index].fn(c);
}

int finish_attract_screen_button_wait(gsp_t *c, ButtonWaitExit exit)
{
    return button_returns[static_cast<unsigned>(exit)].resume(c);
}

bool register_attract_screens(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_screen_wipe(s, WipeCaller::attract, "attract_mode", "ATTRACT::attract_mode.after_wipeout", attract_wiped);
    bind_screen_wipe(s, WipeCaller::aama, "aama_message", "ATTRACT::aama_message.after_wipeout", aama_wiped);
    bind_screen_wipe(s, WipeCaller::copyright, "show_copyright", "ATTRACT::show_copyright.after_wipeout", copyright_wiped);
    bind_screen_wipe(s, WipeCaller::sports, "show_sports_logo", "ATTRACT::show_sports_logo.after_wipeout", sports_wiped);
    bind_screen_wipe(s, WipeCaller::title, "show_title", "ATTRACT::show_title.after_wipeout", title_wiped);
    bind_screen_wipe(s, WipeCaller::gameplay, "show_gameplay", "ATTRACT::__blk39#bug.after_special_wipeout", gameplay_wiped);
    bind_screen_wipe(s, WipeCaller::secret, "octopus_page", "ATTRACT::octopus_page.after_special_wipeout", secret_wiped);
    bind_screen_wipe(s, WipeCaller::operator_message, "show_operatormsg", "ATTRACT::__blk52#nxt.after_wipeout",
                     finish_operator_message);
    bind_text_render(s);
    bind_score_rows(s);
    bind_background_scene(s);
    bind_palette_allocation(s);
    bind_object_lists(s);
    bind_process_lists(s);
    bind_sound_port(s);
    for (int i = 0; i < 16; ++i) a.screens[i] = s(kTargets[i]);
    a.prcslp = s("PRCSLP");
    a.sndsnd = s("SNDSND");
    a.gamstate = s("GAMSTATE");
    a.total_matches = s("total_matches");
    a.loops = s("AMODE_LOOPS");
    a.music_hap = s("MUSIC_HAP");
    a.pageflip = s("dpageflip");
    a.halt = s("HALT");
    a.dtype = s("dtype");
    a.sky = s("IRQSKYE");
    a.scrnlr = s("SCRNLR");
    a.world_x = s("WORLDTLX");
    a.world_y = s("WORLDTLY");
    a.displayon = s("DISPLAYON");
    a.bakmods = s("BAKMODS");
    a.fade_up = s("fade_up");
    a.fade_down = s("fade_down");
    bind_button_wait(s);
    bind_manual_draw_queue(s);
    a.dman = s("dman");
    a.start_match = s("start_match");
    a.set_images = s("DO_SET_IMAGES");
    a.active = s("ACTIVE");
    a.soundsup = s("SOUNDSUP");
    a.round = s("current_round");
    a.match_cnt = s("match_cnt");
    a.rounds[0] = s("p1rounds");
    a.rounds[1] = s("p2rounds");
    a.index1 = s("index1");
    a.belt = s("belt_type");
    a.ladder = s("LADDER");
    a.current = s("CURRENT_LADDER");
    a.num_opps = s("NUM_OPPS");
    a.show_crd = s("SHOW_CRD_FLAG");
    a.cursy = s("mess_cursy");
    a.blow = s("BLOW_0_TO_1");
    a.judder = s("JUDDER_SHADOW");
    a.mvebar = s("MVEBAR_R");
    a.shadow01 = s("SHADOW01");
    a.rd7font = s("RD7FONT");
    a.smwwf2 = s("SMWWF2");
    a.logo_mod = s("logo_mod");
    a.logo_list = s("LOGO_LIST");
    a.rule_str = s("rule_str");
    a.title_mod = s("__blk197#title_mod");
    a.cycle_lava = s("__blk197#cycle_lava");
    a.cyc_t = s("__blk197#cyc_t");
    a.sparkles = s("WHERE_WRESTLMANIA_SPARKLES");
    a.glints = s("SPRINKLE_GLINTS");
    a.random_sparkle = s("RANDOM_SPARKLE");
    a.move_back = s("MOVE_BACK_OFF_SCREEN");
    a.bios_type = s("bios_type");
    a.next_bio = s("next_bio");
    a.nb_save = s("nb_save");
    a.story_bgnd = s("story_bgnd");
    a.remap = s("RemapIO");
    a.port_mode = s("_io_map");
    a.security_trap = s("trap3_handler");
    a.set_addresses = s("SetAddresses");
    a.operator_font = s("osgfont_t");
    a.operator_background = s("dan_test");
    a.scale_out = s("scrn_scaleout");
    a.gold = s("GOLD");
    a.object_list = s("OBJLST");
    a.dips = s("_dipswitch_addr");
    a.baklst = s("BAKLST");
    const char *aama[] = {"#ln1", "#ln2", "#ln2b", "#ln3", "#ln4", "#ln5"};
    for (int i = 0; i < 6; ++i) a.aama_lines[i] = s(aama[i]);
    for (int i = 0; i < 19; ++i) a.copyright_lines[i] = s(("__blk91#ln" + std::to_string(i + 1)).c_str());
    a.blue_grad = s("blue_grad_pal");
    a.gen_mes = s("__blk120#gen_tip_mes");
    a.gen_table = s("__blk120#gen_tip_table");
    a.gen_setup = s("__blk120#gt_line_setup");
    for (const char *n : {"do_the_grad_thang", "hstd_mod", "print_gen_tips", "TURN_SOUNDS_OFF_IF_NEED",
                          "LOGO_CREATLOOP", "show_title2"})
        named[n] = s(std::string(n) == "hstd_mod" ? "ATTRACT::hstd_mod" : n);
    secret = {s("_switch_addr"), s("_switch2_addr"), s("attract_mode"),
              s("DIAGP"), s("HID_P"), s("SUCIDE"), s("__blk312#mk_a0"), s("__blk312#gotit")};
    for (unsigned i = 0; i < std::size(attract_finishes); ++i) {
        const auto exit = static_cast<AttractExit>(i);
        // The credits and bio modules bind and register their diagnostic entries themselves.
        if (exit == AttractExit::credit_page || exit == AttractExit::bio_dissolve) continue;
        const auto &hook = attract_finishes[i];
        const auto address = s(hook.name);
        if (!error.empty()) return false;
        bind_attract_return(exit, address);
        const bool secret_step = exit >= AttractExit::secret_first && exit <= AttractExit::secret_sixth;
        if (!register_native_entry(address, hook.fn, secret_step ? "octopus button result" : hook.name)) {
            error = std::string("cannot register ") + hook.name;
            return false;
        }
    }
    const Hook hooks[] = {
        {"attract_mode", attract_start}, {"ATTRACT::attract_mode.after_wipeout", attract_wiped},
        {"ATTRACT::attract_mode.wake", attract_ready},
        {"octopus_page", [](gsp_t *c) {
            c->r[A14] = rd_word(c, a.gamstate);
            if (c->r[A14] != G::INAMODE) return die(c, secret.suicide);
            return begin_special_wipe(c, WipeCaller::secret);
        }},
        {"ATTRACT::octopus_page.after_special_wipeout", secret_wiped},
        {"ATTRACT::octopus_page.wake", [](gsp_t *c) {
            if (!call_sound_word(c, 0)) return 1;
            return start_shared_backdrop(c, NestedScreenExit::hidden_backdrop);
        }},
        {"ATTRACT::octopus_page.after_generic_display", finish_hidden_backdrop},
        {"ATTRACT::__blk312.wait_but.wake", secret_tick},
        {kBack[0], loop_next<0>},
        {"show_operatormsg", show_operator_message},
        {"ATTRACT::__blk52.nxt.wake", operator_wait},
        {"ATTRACT::__blk52#nxt.after_wipeout", finish_operator_message},
        {"ATTRACT::#no_bleedin_announcer.after_show_time_date", after_time_date},
        {"aama_message", aama_start},
        {"ATTRACT::aama_message.after_wipeout", aama_wiped},
        {"ATTRACT::aama_message.wake1", aama_grad},
        {"ATTRACT::aama_message.wake2", aama_shown},
        {"ATTRACT::aama_message.wake3", aama_wait},
        {"do_the_grad_thang", grad_start},
        {"ATTRACT::do_the_grad_thang.wake", grad_draw},
        {"ATTRACT::loop2.wake", grad_done},
        {"show_gameplay", gameplay_start},
        {"ATTRACT::__blk39#bug.after_close_progress_screen", gameplay_closed},
        {"ATTRACT::__blk39#bug.after_special_wipeout", gameplay_wiped},
        {"ATTRACT::__blk39.bug.wake", gameplay_wait},
        {"ATTRACT::__blk39.x.wake1", gameplay_fade},
        {"ATTRACT::__blk39.x.wake2", gameplay_done},
        {"TURN_SOUNDS_OFF_IF_NEED", [](gsp_t *c) { return sounds_check(c) && !c->stop ? returns(c) : 1; }},
        {"show_copyright", copyright_start},
        {"ATTRACT::show_copyright.after_wipeout", copyright_wiped},
        {"ATTRACT::show_copyright.wake1", copyright_first},
        {"ATTRACT::show_copyright.wake2", copyright_shown},
        {"ATTRACT::show_copyright.wake3", copyright_wait1},
        {"ATTRACT::show_copyright.wake4", copyright_wait2},
        {"print_gen_tips", gen_tips_print},
        {"show_gen_tips", gen_tips_start},
        {"ATTRACT::show_gen_tips.wake1", gen_tips_blow},
        {"ATTRACT::show_gen_tips.wake2", gen_tips_wait},
        {"show_sports_logo", sports_start},
        {"ATTRACT::show_sports_logo.after_wipeout", sports_wiped},
        {"ATTRACT::show_sports_logo.wake1", sports_build},
        {"ATTRACT::show_sports_logo.wake2", sports_fade},
        {"ATTRACT::show_sports_logo.wake3", sports_move},
        {"ATTRACT::show_sports_logo.wake4", sports_wait},
        {"LOGO_CREATLOOP", [](gsp_t *c) { return logo_pieces(c) && !c->stop ? returns(c) : 1; }},
        {"show_title", title_start},
        {"ATTRACT::show_title.after_wipeout", title_wiped},
        {"ATTRACT::show_title.wake1", title_build},
        {"ATTRACT::show_title.wake2", title_shown},
        {"ATTRACT::show_title.wake3", title_wait},
        {"show_title2", title2_start},
        {"ATTRACT::show_title2.wake1", title2_wait},
        {"ATTRACT::show_title2.wake2", title2_done},
        {"__blk197#cycle_lava", lava_start},
        {"ATTRACT::__blk197.x.wake", lava_step},
    };
    for (const auto &hook : hooks) named[hook.name] = s(hook.name);
    if (!error.empty()) return false;
    for (const auto &hook : hooks)
        if (!register_native_entry(named[hook.name], hook.fn, hook.name)) {
            error = std::string("cannot register ") + hook.name;
            return false;
        }
    for (unsigned i = 0; i < std::size(button_returns); ++i) {
        const auto &target = button_returns[i];
        const auto address = s(target.name);
        if (!error.empty()) return false;
        bind_button_wait_return(static_cast<ScreenWait>(i), address);
        if (!register_native_entry(address, target.resume, target.name)) {
            error = std::string("cannot register ") + target.name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

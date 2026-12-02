// AWARD.ASM: the bars of awards won in the match, shown after its last round - one bar per award, its text and up
// to three icons, sliding in and out side by side as a state machine advances (create_end_rnd_awards).
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

#include <string>
#include <utility>

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sys;
constexpr uint32_t kRecord = 6;                     // BONUS_RECORD_SIZE: bar, text, 3 icons, end x | last
constexpr uint32_t kBars = G::NUM_AWARDS * 2;        // MAX_BONUS_BARS
constexpr uint32_t kVelocity = 20u << 16;           // [BONUS_BAR_VEL,0]
constexpr uint32_t kEnd = 180;                      // BONUS_BAR_END_XPOS
constexpr int32_t kText = (kEnd + 22) / 2;          // -BONUS_LTEXT_START_XPOS
constexpr int32_t kIcon[3] = {22, 37, 52};          // -BONUS_ICONn_START_XPOS
constexpr uint32_t kDma = S::DMAWNZ | D::M_3D | D::M_SCRNREL;
constexpr uint32_t pos(int32_t whole) { return static_cast<uint32_t>(whole) << 16; }

struct {
    uint32_t prcslp, sucide, rumble, bars, state, ok_to_die, icons, awards[2], bar_image, palettes[2], icon_1, icon_5,
        icon_10;
    uint32_t get_num_awards, adjust_text, total_icons, adjust_perfects, buttons, zip;
    uint32_t made[5], deleted[5];
    uint32_t zip_wait, zout_wake, second_wake, zin_start_wake, zin_wake, hold_wake;
    uint32_t state_wake, end_wake, quick_wake;
} a;

native::Probe p_none("create_player_awards: no awards"), p_bar("create_player_awards: a bar"),
    p_two("create_player_awards: 2nd icon"), p_three("create_player_awards: 3rd icon"),
    p_small("get_bbicons: under 5"), p_four("get_bbicons: 4 shown as 3"), p_mid("get_bbicons: 5-9"),
    p_ten("get_bbicons: 10 or more"), p_out("zip_award_bar: out"), p_in("zip_award_bar: back in"),
    p_last("zip_award_bar: the last bar stays"), p_rumble("create_end_rnd_awards: rumble"),
    p_quick("create_end_rnd_awards: a button: quick"), p_next("create_end_rnd_awards: next state"),
    p_done("create_end_rnd_awards: all shown"), p_abort("create_end_rnd_awards: end wait cut short");

int sleep_ticks(gsp_t *c, uint32_t ticks, uint32_t wake) { return sleep(c, a.prcslp, ticks, wake); }  // SLEEPK

bool zero(gsp_t *c, uint32_t value)
{
    set_result_flags(c, value);
    return c->z;
}

// get_bbicons (a0 the count's long, a9 where the images go): one icon per award, a 5 for five, a 10 for ten or more;
// a 0 after them.
bool bar_icons(gsp_t *c)
{
    auto &r = c->r;
    const auto a0 = r[A0], a1 = r[A1], a9 = r[A9];
    r[SP] -= 96;  // PUSH a0,a1,a9
    r[A0] = rd_long(c, r[A0]);
    auto store = [&](uint32_t image) {
        wr_long(c, r[A9], image);
        r[A9] += 32;
    };
    gsp_sub(c, r[A0], 5, 0);
    if (c->n ^ c->v) {
        native::hit(p_small);
        r[A1] = a.icon_1;
        gsp_sub(c, r[A0], 4, 0);
        if (!(c->n ^ c->v)) {
            native::hit(p_four);
            r[A0] = gsp_sub(c, r[A0], 1, 0);
        }
        do store(r[A1]);
        while (--r[A0]);
    } else if (gsp_sub(c, r[A0], 10, 0), c->n ^ c->v) {
        native::hit(p_mid);
        if (gsp_sub(c, r[A0], 5, 0)) {
            gsp_sub(c, r[A0], 7, 0);
            if (!(c->n ^ c->v)) r[A0] = 7;
            r[A1] = a.icon_1;
            do {
                store(r[A1]);
                r[A0] = gsp_sub(c, r[A0], 1, 0);
            } while (gsp_sub(c, r[A0], 5, 0));
        }
        r[A1] = a.icon_5;
        store(r[A1]);
    } else {
        native::hit(p_ten);
        store(r[A0] = a.icon_10);
    }
    r[A0] = 0;
    c->z = 1;
    wr_long(c, r[A9], 0);
    r[SP] += 96;
    r[A9] = a9;
    r[A1] = a1;
    r[A0] = a0;
    return true;
}

// MMTM SP,a1,a8 / CALLA BEGINOBJ(P) / MOVE A8,*A9+,L / MMFM SP,a1,a8 (BEGINOBJ logs its caller).
bool bar_object(gsp_t *c, uint32_t back, bool palette = false)
{
    auto &r = c->r;
    const auto a1 = r[A1], a8 = r[A8];
    r[SP] -= 64;
    gsp_push(c, back);
    const bool ok = palette ? begin_palette_object(c) : begin_object(c);
    gsp_pop(c);
    if (!ok) return false;
    wr_long(c, r[A9], r[A8]);
    r[A9] += 32;
    r[SP] += 64;
    r[A8] = a8;
    r[A1] = a1;
    return true;
}

bool right(gsp_t *c) { return !zero(c, c->r[A8]); }  // MOVE A8,A8 / JRNZ: player 2's bars, on the right

// create_player_awards (a8 the player): a bar for each award of his match (at most six), each with its zip process;
// none: award_ok_to_die counts him done.
bool player_awards(gsp_t *c)
{
    auto &r = c->r;
    r[A9] = a.bars;
    r[A10] = a.awards[0];
    r[A7] = a.icons;
    if (right(c)) {
        r[A9] = gsp_add(c, r[A9], kBars * kRecord * 32, 0);
        r[A7] = gsp_add(c, r[A7], kBars * 3 * 32, 0);
        r[A10] = a.awards[1];
    }
    if (!call(c, a.get_num_awards)) return false;
    if (zero(c, r[A10])) {
        native::hit(p_none);
        r[A9] = gsp_add(c, rd_long(c, a.ok_to_die), 1, 0);
        wr_long(c, a.ok_to_die, r[A9]);
        return true;
    }
    auto push_a0 = [&] { r[SP] -= 32; wr_long(c, r[SP], r[A0]); };
    auto pull_a0 = [&] { r[A0] = rd_long(c, r[SP]); r[SP] += 32; };
    r[A0] = r[A7];
    push_a0();
    r[A11] = 1;
    r[A1] = pos(230);  // BONUS_BAR_YPOS
    r[A3] = 0x1800;
    r[A5] = G::TYPVELALWAYS;
    r[A6] = 0;
    r[A7] = 0;
    c->z = 1;
    do {
        native::hit(p_bar);
        r[A2] = a.bar_image;
        r[A0] = pos(399);
        r[A4] = kDma;
        r[B0] = a.palettes[0];
        if (!right(c)) {
            r[A0] = 0;
            c->z = 1;
            r[A4] = kDma | D::M_FLIPH;
            r[B0] = a.palettes[1];
        }
        if (!bar_object(c, a.made[0], true)) return false;
        r[A4] = kDma;
        pull_a0();
        r[A2] = rd_long(c, r[A0] + 64);
        push_a0();
        r[A0] = right(c) ? pos(399 + kText) : pos(-kText);
        r[A3] = gsp_add(c, r[A3], 0x10, 0);
        if (!bar_object(c, a.made[1])) return false;
        pull_a0();
        {
            const Frame f(c);
            bar_icons(c);
        }
        push_a0();
        r[A0] = right(c) ? pos(399 + kIcon[0]) : pos(-kIcon[0]);
        r[A3] = gsp_add(c, r[A3], 0x10, 0);
        r[A2] = rd_long(c, r[A9]);
        if (!bar_object(c, a.made[2])) return false;
        // icons 2 and 3 while there are images; #no_2nd_icon clears both slots, #no_more_icons the last
        auto empty = [&](int slots) {
            for (int i = 0; i < slots; ++i) {
                r[A2] = 0;
                c->z = 1;
                wr_long(c, r[A9], 0);
                r[A9] += 32;
            }
        };
        if (zero(c, r[A2] = rd_long(c, r[A9]))) empty(2);
        else {
            for (int icon = 1; icon < 3; ++icon) {
                native::hit(icon == 1 ? p_two : p_three);
                r[A0] = right(c) ? pos(399 + kIcon[icon]) : pos(-kIcon[icon]);
                r[A3] = gsp_add(c, r[A3], 0x10, 0);
                if (!bar_object(c, a.made[2 + icon])) return false;
                if (icon == 2) break;
                if (zero(c, r[A2] = rd_long(c, r[A9]))) {
                    empty(1);
                    break;
                }
            }
        }
        r[A0] = right(c) ? 399 - kEnd : kEnd;
        wr_word(c, r[A9], r[A0]);
        r[A9] += 16;
        r[A0] = 0;
        c->z = 1;
        wr_word(c, r[A9], 0);
        r[A9] += 16;
        if (!call(c, a.adjust_text)) return false;
        const auto a1 = r[A1], a7 = r[A7];
        r[SP] -= 64;  // MMTM SP,a1,a7
        const bool ok = create(c, G::AWARD_PID, a.zip);
        r[SP] += 64;
        r[A7] = a7;
        r[A1] = a1;
        if (!ok) return false;
        r[A11] = gsp_add(c, r[A11], 1, 0);
        pull_a0();
        r[A0] = gsp_add(c, r[A0], 96, 0);
        push_a0();
    } while (--r[A10]);
    r[A0] = 1;
    r[A9] -= 16;
    wr_word(c, r[A9], 1);  // the last bar
    pull_a0();
    return true;
}

// The parts of bar record a9 (bar, text, icon 1, icons 2 and 3 if any) moved by a1 in x.
void move_bar(gsp_t *c)
{
    auto &r = c->r;
    for (uint32_t part = 0; part < 5; ++part) {
        r[A10] = rd_long(c, r[A9] + part * 32);
        set_result_flags(c, r[A10]);
        if (part >= 3 && c->z) return;
        r[A14] = gsp_add(c, rd_long(c, r[A10] + D::OXVAL), r[A1], 0);
        wr_long(c, r[A10] + D::OXVAL, r[A14]);
    }
}

// PUSHP a0,a1 / SLEEPK 1.
int bar_tick(gsp_t *c, uint32_t wake)
{
    for (int reg : {A0, A1}) {
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[reg]);
    }
    return sleep_ticks(c, 1, wake);
}
// PULLP a0,a1; Z: the bar is at x a0.
bool bar_arrived(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A1, A0}) {
        r[reg] = gsp_ld(c, r[A12], 1);
        r[A12] += c->fs[1];
    }
    set_result_flags(c, r[A0]);
    r[A10] = rd_word(c, rd_long(c, r[A9]) + D::OXPOS);
    return !gsp_sub(c, r[A0], r[A10], 0);
}

int zip_exit(gsp_t *c)
{
    auto &r = c->r;
    for (uint32_t part = 0; part < 5; ++part) {
        r[A0] = rd_long(c, r[A9] + part * 32);
        set_result_flags(c, r[A0]);
        if (part >= 3 && c->z) break;
        gsp_push(c, a.deleted[part]);
        const bool ok = delete_object(c, r[A0]);
        gsp_pop(c);
        if (!ok) return 1;
    }
    return die(c, a.sucide);
}

// The last bar of a side stays until award_ok_to_die reaches 4.
int hold_last(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = rd_long(c, a.ok_to_die);
    if (!gsp_sub(c, r[A10], 4, 0)) return zip_exit(c);
    return sleep_ticks(c, 1, a.hold_wake);
}

int zip_in_tick(gsp_t *c)
{
    move_bar(c);
    return bar_tick(c, a.zin_wake);
}

int wait_second_state(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = rd_long(c, a.state);
    gsp_sub(c, r[A11], r[A10], 0);
    if ((c->n ^ c->v) || c->z) return sleep_ticks(c, 3, a.zin_start_wake);
    return sleep_ticks(c, 1, a.second_wake);
}

int zip_out_tick(gsp_t *c)
{
    move_bar(c);
    return bar_tick(c, a.zout_wake);
}

// zip_award_bar (process; a8 the player, a9 just past his bar's record, a11 its state): when the state machine
// reaches it, the bar slides out to its end; at the next state back in and gone - the last stays.
int zip_wait(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = rd_long(c, a.state);
    if (gsp_sub(c, r[A11], r[A10], 0)) return sleep_ticks(c, 1, a.zip_wait);
    native::hit(p_out);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xB6}})) return 1;  // ZIP_IN_SOUND
    r[A9] = gsp_sub(c, r[A9], kRecord * 32, 0);
    r[A11] = gsp_add(c, r[A11], 1, 0);
    r[A0] = rd_word(c, r[A9] + (kRecord - 1) * 32);
    r[A1] = right(c) ? 0u - kVelocity : kVelocity;
    return zip_out_tick(c);
}

int zout_wake(gsp_t *c)
{
    auto &r = c->r;
    if (!bar_arrived(c)) return zip_out_tick(c);
    r[A10] = rd_word(c, r[A9] + (kRecord - 1) * 32 + 16);
    if (!zero(c, r[A10])) {
        native::hit(p_last);
        r[A10] = gsp_add(c, rd_long(c, a.ok_to_die), 1, 0);
        wr_long(c, a.ok_to_die, r[A10]);
        return hold_last(c);
    }
    return wait_second_state(c);
}

int zip_in(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_in);
    if (right(c)) {
        r[A1] = kVelocity;
        r[A0] = 399;
    } else {
        r[A1] = 0u - kVelocity;
        r[A0] = 0;
        c->z = 1;
    }
    return zip_in_tick(c);
}

int zin_wake(gsp_t *c)
{
    if (!bar_arrived(c)) return zip_in_tick(c);
    return zip_exit(c);
}

// create_end_rnd_awards (process; a10 the winner): his match's award bars, a new one every 3/4 second (quicker with
// a button); award_ok_to_die 3 when done.
int state_wait(gsp_t *c) { return sleep_ticks(c, 1, a.state_wake); }

int state_check(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = rd_long(c, a.ok_to_die);
    if (gsp_sub(c, r[A10], 1, 0)) return state_wait(c);
    native::hit(p_done);
    for (uint32_t player : {0u, 1u}) {
        r[A8] = player;
        if (!call(c, a.total_icons)) return 1;
    }
    r[A8] = D::TSEC / 2;
    return sleep_ticks(c, 1, a.end_wake);
}

bool button_down(gsp_t *c)
{
    if (!call(c, a.buttons)) return false;
    return true;
}

int state_wake(gsp_t *c)
{
    auto &r = c->r;
    if (!button_down(c)) return 1;
    if (!c->z) {
        native::hit(p_quick);
        return sleep_ticks(c, 5, a.quick_wake);
    }
    if (--r[A9]) return state_check(c);
    native::hit(p_next);
    r[A8] = gsp_add(c, r[A8], 1, 0);
    wr_long(c, a.state, r[A8]);
    set_result_flags(c, r[A9] = D::TSEC * 3 / 4);
    return state_wait(c);
}

int quick_wake(gsp_t *c)
{
    auto &r = c->r;
    r[A8] = gsp_add(c, r[A8], 1, 0);
    wr_long(c, a.state, r[A8]);
    return state_check(c);
}

int end_wake(gsp_t *c)
{
    auto &r = c->r;
    if (!button_down(c)) return 1;
    if (!c->z) native::hit(p_abort);
    else if (--r[A8]) return sleep_ticks(c, 1, a.end_wake);
    r[A8] = 3;
    wr_long(c, a.ok_to_die, 3);
    return die(c, a.sucide);
}

int end_round_awards(gsp_t *c)
{
    auto &r = c->r;
    if (!zero(c, r[A14] = rd_word(c, a.rumble))) {
        native::hit(p_rumble);
        return die(c, a.sucide);
    }
    if (!call(c, a.adjust_perfects)) return 1;
    r[A9] = a.bars;
    r[A11] = 0;
    for (r[A8] = kBars * kRecord * 2; r[A8]; --r[A8]) {
        wr_long(c, r[A9], 0);
        r[A9] += 32;
    }
    r[A8] = 0;
    wr_long(c, a.state, 0);
    r[A8] = rd_word(c, r[A10] + P::PLYR_SIDE);
    {
        const Frame f(c);
        if (!player_awards(c)) return 1;
    }
    r[A8] = 1;
    wr_long(c, a.state, 1);
    set_result_flags(c, r[A9] = D::TSEC * 3 / 4);
    return state_wait(c);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
}  // namespace

bool register_award_bars(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.rumble = s("royal_rumble");
    a.bars = s("bar_obj_ptr");
    a.state = s("player_award_state");
    a.ok_to_die = s("award_ok_to_die");
    a.icons = s("picon");
    a.awards[0] = s("p1mtch_award");
    a.awards[1] = s("p2mtch_award");
    a.bar_image = s("BONUSBAR");
    a.palettes[0] = s("DPLT_R_P");
    a.palettes[1] = s("DPLT_B_P");
    a.icon_1 = s("BICON_1");
    a.icon_5 = s("BICON_5");
    a.icon_10 = s("BICON_10");
    a.get_num_awards = s("get_num_awards");
    a.adjust_text = s("adjust_text_position");
    a.total_icons = s("total_icons");
    a.adjust_perfects = s("adjust_perfects");
    a.buttons = s("get_all_buttons_cur");
    a.zip = s("zip_award_bar");
    a.made[0] = s("AWARD::__blk262#do_bar.after_beginobjp");
    a.made[1] = s("AWARD::__blk262#do_text.after_beginobj");
    a.made[2] = s("AWARD::__blk262#do_icon_1.after_beginobj");
    a.made[3] = s("AWARD::__blk262#do_icon_2.after_beginobj");
    a.made[4] = s("AWARD::__blk262#do_icon_3.after_beginobj");
    for (unsigned i = 0; i < 5; ++i)
        a.deleted[i] = s(("AWARD::__blk239#zip_exit.after_delobj." + std::to_string(i + 1)).c_str());
    a.zip_wait = s("AWARD::zip_award_bar.wake");
    a.zout_wake = s("AWARD::__blk239.zout_done.wake");
    a.second_wake = s("AWARD::__blk239.wait_2nd_state.wake");
    a.zin_start_wake = s("AWARD::__blk239.zip_in.wake");
    a.zin_wake = s("AWARD::__blk239.zin_done.wake");
    a.hold_wake = s("AWARD::__blk239.no_zip_in_wait.wake");
    a.state_wake = s("AWARD::__blk281.state_loop1.wake");
    a.end_wake = s("AWARD::__blk281.wait.wake");
    a.quick_wake = s("AWARD::__blk281.quick_states.wake");
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("get_bbicons"), entry<bar_icons>},
        {s("create_player_awards"), entry<player_awards>},
        {a.zip, zip_wait},
        {a.zip_wait, zip_wait},
        {a.zout_wake, zout_wake},
        {a.second_wake, wait_second_state},
        {a.zin_start_wake, zip_in},
        {a.zin_wake, zin_wake},
        {a.hold_wake, hold_last},
        {s("create_end_rnd_awards"), end_round_awards},
        {a.state_wake, state_wake},
        {a.quick_wake, quick_wake},
        {a.end_wake, end_wake},
    };
    for (const auto &[address, fn] : entries)
        if (!gsp_native_register_entry(address, fn, "award bars")) {
            error = "cannot register the award bars";
            return false;
        }
    return true;
}
}  // namespace wwf::game

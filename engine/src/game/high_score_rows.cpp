// HSTD.ASM: the rows of the high score pages (score, initials, spears, rank, the beaten wrestlers' icons), their
// text helpers (strip_white, val_to_dec_tenths_asc), the shadow under the title (JUDDER_SHADOW) and the colour
// cyclers.
#include "game/cmos.h"
#include "game/decimal.h"
#include "game/high_scores.h"
#include "game/text_render.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace S = eq::sys;
namespace L = eq::link;
constexpr uint32_t kInits = 64;  // HS_INITS: after the long score

struct {
    uint32_t buffer, work, ascii, space, spacing, ignore, x, y, palette, z, starting, not_blank;
    uint32_t copy_special, copy_buffer, bad_audit;
    uint32_t font18, osgemd, wsf14, score_pal, rank_pal, gold, blue, spear, initials_and, barbutt, bar_pal, dot,
        names, croutons, icon_dot, dot_text, zero_text, shadow, setup_back, cycle, cycpid, blue_cycle, ruby,
        cycle_table[2];
} a;

native::Probe strip("strip_white"), strip_none("strip_white: all spaces"), tenths("val_to_dec_tenths_asc"),
    tenths_zero("val_to_dec_tenths_asc: .0"), tag_row("draw_tag_table_entry"), pin_row("draw_pinspeed_table_entry"),
    streak_row("draw_winstreak_table_entry"), beaten_row("draw_beaten_table_entry"),
    beaten_blank("draw_beaten_table_entry: no wrestlers beaten"), beaten_icon("draw_beaten_table_entry: an icon"),
    beaten_dots("draw_beaten_table_entry: dots for the rest"), each_row("draw_each_*_table_entry"),
    each_current("draw_each_*_table_entry: the current entry blue"), judder("JUDDER_SHADOW"),
    cycler("hscore_colcyc");

uint32_t low(uint32_t v) { return v & 0xFFFFu; }
uint32_t row(uint32_t v) { return v & 0xFFFF0000u; }

void set_font(gsp_t *c, uint32_t ascii, uint32_t space, uint32_t spacing)
{
    store_field(c, a.ascii, 1, ascii);
    wr_word(c, a.space, space);
    wr_word(c, a.spacing, spacing);
    wr_word(c, a.ignore, 0);
    c->r[A0] = 0;
}
void set_cursor(gsp_t *c, uint32_t x, uint32_t y)
{
    wr_word(c, a.x, x);
    wr_word(c, a.y, y);
    c->r[A0] = y;
}

// BEGINOBJW / BEGINOBJWP: image a2 at [x, y] (16.16), z, DMAWNZ, CLSNEUT, still.
bool world_object(gsp_t *c, uint32_t x, uint32_t y, uint32_t image, uint32_t z)
{
    return call_cpp<begin_world_object>(c, {{A0, x}, {A1, y}, {A2, image}, {A3, z}, {A4, S::DMAWNZ},
                                            {A5, eq::game::CLSNEUT}, {A6, 0}, {A7, 0}});
}

// The two spears left of the initials (z 0x1000 / 0x1001).
bool spears(gsp_t *c)
{
    auto &r = c->r;
    const auto y = row(r[A9]) + (2u << 16);
    return world_object(c, gsp_sub(c, r[A9] << 16, 8u << 16, 0), y, a.spear, 0x1000) &&
           world_object(c, gsp_add(c, r[A9] << 16, 13u << 16, 0), y, a.spear, 0x1001);
}

// The initials of entry a8 (+ offset) read from CMOS into `to`, `count` of them (a1 left after them).
void read_initials(gsp_t *c, uint32_t to, uint32_t offset, uint32_t count)
{
    auto &r = c->r;
    r[A1] = to;
    r[A7] = r[A8] + offset;
    r[A2] = count;
    do {
        read_cmos(c, CmosSize::byte, true);
        write_raw(c, r[A1], 8, r[A0]);
        r[A1] = gsp_add(c, r[A1], 8, 0);
    } while (--r[A2]);
}

// "#n" (n decimal) in message_buffer, or just n from message_buffer when `hash` is false.
bool rank_text(gsp_t *c, uint32_t number, bool hash)
{
    auto &r = c->r;
    if (hash) {
        write_raw(c, a.buffer, 8, '#');
        r[A1] = gsp_add(c, r[A1], 8, 0);
    }
    c->c = 0;
    set_result_flags(c, r[A0] = pack_decimal(number));
    r[A1] = r[A0];
    r[A2] = a.buffer + (hash ? 8 : 0);
    decimal_digits(c);
    r[A0] = 0;
    wr_word(c, r[A2], 0);
    r[A2] += 16;
    return true;
}

// The rank in wsf14 at [y,x] a9 (x moved by dx), z 0x1003.
bool print_rank(gsp_t *c, int dx)
{
    set_font(c, a.wsf14, 7, 0);
    set_cursor(c, low(low(c->r[A9]) + dx), c->r[A9] >> 16);
    store_field(c, a.palette, 1, a.rank_pal);
    store_field(c, a.z, 1, 0x1003);
    return call_cpp<print_buffer_with_z>(c);
}
} // namespace

// strip_white: the a3 characters of work_buffer without leading or trailing spaces into message_buffer, NUL
// terminated (all spaces: all of them). a0-a2 kept.
void strip_white(gsp_t *c)
{
    auto &r = c->r;
    native::hit(strip);
    const auto keep0 = r[A0], keep1 = r[A1], keep2 = r[A2];
    set_stack_pointer(c, stack_pointer(c) - 96);
    r[A0] = a.work;
    r[A3] = gsp_sll(c, gsp_sub(c, r[A3], 1, 0), 3);
    r[A1] = r[A3] + a.work;
    for (;;) {
        r[A2] = gsp_sext(read_raw(c, r[A0], 8), 8);
        if (r[A2] != 0x20 || !r[A2]) break;
        r[A0] = gsp_add(c, r[A0], 8, 0);
    }
    for (;;) {
        r[A2] = gsp_sext(read_raw(c, r[A1], 8), 8);
        if (r[A2] && r[A2] != 0x20) break;
        if (r[A1] == a.work) break;
        r[A1] = gsp_sub(c, r[A1], 8, 0);
    }
    r[A1] = gsp_add(c, r[A1], 8, 0);
    r[A2] = a.buffer;
    gsp_sub(c, r[A1], r[A0], 0);
    if (static_cast<int32_t>(r[A1]) <= static_cast<int32_t>(r[A0])) {
        native::hit(strip_none);
        r[A0] = a.work;
        r[A1] = r[A3] + a.work;
    }
    for (;;) {
        r[A14] = gsp_sext(read_raw(c, r[A0], 8), 8);
        write_raw(c, r[A2], 8, r[A14]);
        r[A0] = gsp_add(c, r[A0], 8, 0);
        gsp_sub(c, r[A1], r[A0], 0);
        if (r[A1] == r[A0]) break;
        r[A2] = gsp_add(c, r[A2], 8, 0);
    }
    r[A2] = gsp_add(c, r[A2], 8, 0);
    r[A1] = 0;
    wr_word(c, r[A2], 0);
    set_stack_pointer(c, stack_pointer(c) + 96);
    r[A0] = keep0;
    r[A1] = keep1;
    r[A2] = keep2;
}

// val_to_dec_tenths_asc: a0 (hundredths) as "seconds.tenths" in message_buffer (a1-a6 kept).
bool tenths_to_text(gsp_t *c)
{
    auto &r = c->r;
    native::hit(tenths);
    uint32_t keep[6];
    for (int i = 0; i < 6; ++i) keep[i] = r[A1 + i];
    set_stack_pointer(c, stack_pointer(c) - 6 * 32);
    r[A3] = 10;
    r[A1] = r[A0] / 10;
    r[A0] = r[A1];
    r[A1] = r[A0] / 10;
    r[A2] = 10;
    r[A3] = r[A0] % 10;
    set_result_flags(c, r[A3]);
    save_register(c, r[A3]);
    r[A0] = r[A1];
    bool ok = call_cpp<format_decimal_text>(c, {{A1, 1000}}) && call_cpp<copy_formatted_text>(c) && call_cpp<append_rom_text>(c, {{A4, a.dot_text}});
    if (ok) {
        r[A3] = restore_register(c);
        r[A0] = r[A3];
        set_result_flags(c, r[A0]);
        if (r[A0] == 0) {
            native::hit(tenths_zero);
            ok = call_cpp<append_rom_text>(c, {{A4, a.zero_text}});
        } else
            ok = call_cpp<format_decimal_text>(c, {{A1, 10}}) && call_cpp<append_formatted_text>(c);
    }
    if (!ok) return false;
    set_stack_pointer(c, stack_pointer(c) + 6 * 32);
    for (int i = 0; i < 6; ++i) r[A1 + i] = keep[i];
    return true;
}

namespace {
// The score part of the tag, pin speed and win streak rows: its label object (a2 from the page, a1 its x offset),
// then the score read from CMOS (PUSH a7, a8, a5, a6 around the object).
bool score_label(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A7]);
    save_register(c, r[A8]);
    save_register(c, r[A5]);
    save_register(c, r[A6]);
    if (!world_object(c, gsp_add(c, r[A10] << 16, r[A1], 0), row(r[A10]) + (4u << 16), r[A2], 0x1000)) return false;
    r[A6] = restore_register(c);
    r[A5] = restore_register(c);
    r[A8] = restore_register(c);
    r[A7] = r[A8];
    read_cmos(c, CmosSize::long_word);
    if (r[A0]) c->c = 0;
    set_result_flags(c, r[A0] = unpack_decimal(r[A0], c->fs[1]));
    return true;
}

bool print_score(gsp_t *c)
{
    set_font(c, a.font18, 10, rd_word(c, a.spacing));
    set_cursor(c, low(low(c->r[A10]) + c->r[A6]), c->r[A10] >> 16);
    store_field(c, a.palette, 1, a.score_pal);
    return call_cpp<print_right_buffer>(c);
}

// The initials of one player: from work_buffer, stripped, centred at x (osgemd, palette a11).
bool print_initials(gsp_t *c, uint32_t x, uint32_t count, bool stripped)
{
    auto &r = c->r;
    if (stripped) {
        r[A3] = count;
        const Frame f(c);
        strip_white(c);
    }
    r[A0] = 0;
    write_raw(c, r[A1], 8, 0);
    set_font(c, a.osgemd, 10, 0);
    set_cursor(c, x, r[A10] >> 16);
    store_field(c, a.palette, 1, r[A11]);
    return call_cpp<print_centered_buffer>(c);
}

// draw_tag_table_entry: the time, both partners' initials and the joining art, the spears and "#10-a7".
bool tag_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(tag_row);
    if (!score_label(c)) return false;
    {
        const Frame f(c);
        if (!tenths_to_text(c)) return false;
    }
    wr_word(c, a.spacing, 2);
    if (!print_score(c)) return false;
    read_initials(c, a.work, kInits, 5);
    if (!print_initials(c, low(low(r[A10]) + 30), 5, true)) return false;
    save_register(c, r[A8]);
    r[B0] = r[A11];
    if (!call_cpp<begin_palette_object>(c, {{A0, gsp_add(c, r[A10] << 16, 0x52u << 16, 0)}, {A1, row(r[A10])},
            {A2, a.initials_and}, {A3, 0x1799}, {A4, S::DMAWNZ}, {A5, eq::game::CLSNEUT}, {A6, 0}, {A7, 0}}))
        return false;
    r[A8] = restore_register(c);
    read_initials(c, a.work, kInits + L::HS_SIZE, 5);
    if (!print_initials(c, low(low(r[A10]) + 155), 5, true) ||
        !spears(c))
        return false;
    r[A7] = restore_register(c);
    return rank_text(c, 10 - r[A7], true) && print_rank(c, 0);
}

// draw_pinspeed_table_entry: the time, three initials, the spears, the wrestler's name (the fourth byte) and the rank.
bool pin_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(pin_row);
    if (!score_label(c)) return false;
    {
        const Frame f(c);
        if (!tenths_to_text(c)) return false;
    }
    wr_word(c, a.spacing, 2);
    if (!print_score(c)) return false;
    read_initials(c, a.buffer, kInits, 3);
    read_cmos(c, CmosSize::byte, true);
    save_register(c, r[A0]);
    if (!print_initials(c, low(low(r[A10]) + 0x17), 3, false) || !spears(c)) return false;
    r[A0] = restore_register(c);
    r[A0] = gsp_add(c, gsp_sll(c, gsp_sub(c, r[A0], 'A', 0), 5), a.names, 0);
    r[A2] = load_field(c, r[A0], 1);
    if (!world_object(c, gsp_add(c, r[A9] << 16, 302u << 16, 0), row(r[A9]) + (7u << 16), r[A2], 0x1001))
        return false;
    r[A7] = restore_register(c);
    return rank_text(c, 10 - r[A7], true) && print_rank(c, 0);
}

// draw_winstreak_table_entry: the wins (copied by a5), three initials, a spear and a bar butt, the place (19-a7).
bool streak_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(streak_row);
    if (!score_label(c) || !call_cpp<format_decimal_text>(c, {{A1, 9999999}})) return false;
    r[A0] = 0;
    wr_word(c, a.spacing, 0);
    const auto copy = r[A5];
    if (!(copy == a.copy_buffer ? call_cpp<copy_formatted_text>(c) : call(c, copy))) return false;
    wr_word(c, a.ignore, 0);
    store_field(c, a.ascii, 1, a.font18);
    wr_word(c, a.space, 10);
    set_cursor(c, low(low(r[A10]) + r[A6]), r[A10] >> 16);
    store_field(c, a.palette, 1, a.score_pal);
    if (!call_cpp<print_centered_buffer>(c)) return false;
    read_initials(c, a.work, kInits, 3);
    if (!print_initials(c, low(low(r[A10]) + 0x17), 3, true)) return false;
    const auto y = row(r[A9]) + (2u << 16);
    if (!world_object(c, gsp_sub(c, r[A9] << 16, 8u << 16, 0), y, a.spear, 0x1000)) return false;
    r[B0] = a.bar_pal;
    if (!call_cpp<begin_world_palette_object>(c, {{A0, gsp_sub(c, r[A9] << 16, 10u << 16, 0)}, {A1, y},
            {A2, a.barbutt}, {A3, 0x1001}, {A4, S::DMAWNZ}, {A5, eq::game::CLSNEUT}, {A6, 0}, {A7, 0}}))
        return false;
    r[A7] = restore_register(c);
    return rank_text(c, 19 - r[A7], false) && print_rank(c, -4);
}

// draw_beaten_table_entry: an icon for each wrestler beaten (a byte of 4 bits each in the score), dots for the
// rest, the five initials, the spears and the rank (starting_num).
bool beaten_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(beaten_row);
    save_register(c, r[A7]);
    save_register(c, r[A9]);
    save_register(c, r[A10]);
    r[A7] = r[A8];
    read_cmos(c, CmosSize::long_word);
    r[A9] = r[A0];
    set_result_flags(c, r[A9]);
    if (r[A9] == 0) {
        native::hit(beaten_blank);
        r[A0] = 1;
        wr_word(c, a.not_blank, 1);
    }
    r[A10] = 8;
    r[A3] = 0;
    r[A1] = restore_register(c);
    save_register(c, r[A1]);
    r[A0] = r[A1] << 16;
    r[B0 + 4] = 0;
    r[A1] = gsp_add(c, r[A1], 2u << 16, 0);
    const auto keep = [&](uint32_t (&saved)[5]) {
        int i = 0;
        for (int reg : {A0, A1, A3, A8, A11}) saved[i++] = r[reg];
        set_stack_pointer(c, stack_pointer(c) - 5 * 32);
    };
    const auto back = [&](const uint32_t (&saved)[5]) {
        int i = 0;
        for (int reg : {A0, A1, A3, A8, A11}) r[reg] = saved[i++];
        set_stack_pointer(c, stack_pointer(c) + 5 * 32);
    };
    do {
        const auto bits = r[A9];
        r[A9] = gsp_srl(c, r[A9], 1);
        if (bits & 1) {
            native::hit(beaten_icon);
            uint32_t saved[5];
            keep(saved);
            r[A2] = load_field(c, a.croutons + (r[A3] << 5), 1);
            if (!world_object(c, r[A0], r[A1], r[A2], 0x1000)) return false;
            r[A3] = 0x01000100u;
            wr_long(c, r[A8] + eq::display::OSCALE, r[A3]);
            back(saved);
            r[A0] = gsp_add(c, r[A0], 0x30u << 16, 0);
            ++r[B0 + 4];
        }
        r[A9] = gsp_srl(c, r[A9], 3);
        r[A3] = gsp_add(c, r[A3], 1, 0);
        r[A10] = gsp_sub(c, r[A10], 1, 0);
    } while (r[A10] != 0);
    {
        uint32_t saved[5];
        keep(saved);
        r[B0 + 5] = gsp_sub(c, 8, r[B0 + 4], 0);
        if (r[B0 + 5] != 0) {
            native::hit(beaten_dots);
            r[A10] = r[B0 + 5];
            r[A0] = gsp_add(c, r[A0], 10u << 16, 0);
            do {
                const auto x = r[A0], y = r[A1];
                set_stack_pointer(c, stack_pointer(c) - 64);
                if (!world_object(c, x, y, a.icon_dot, 0x1000)) return false;
                set_stack_pointer(c, stack_pointer(c) + 64);
                r[A0] = gsp_add(c, x, 0x30u << 16, 0);
                r[A1] = y;
                r[A10] = gsp_sub(c, r[A10], 1, 0);
            } while (r[A10] != 0);
        }
        back(saved);
    }
    r[A10] = restore_register(c);
    r[A9] = restore_register(c);
    read_initials(c, a.buffer, kInits, 5);
    r[A0] = 0;
    write_raw(c, r[A1], 8, 0);
    set_font(c, a.osgemd, 10, 0);
    set_cursor(c, low(low(r[A9]) + 50), r[A9] >> 16);
    store_field(c, a.palette, 1, r[A11]);
    store_field(c, a.z, 1, 0x1003);
    if (!call_cpp<print_buffer_with_z>(c)) return false;
    save_register(c, r[A1]);
    if (!spears(c)) return false;
    r[A1] = restore_register(c);
    r[A7] = restore_register(c);
    return rank_text(c, rd_word(c, a.starting), true) && print_rank(c, 0);
}

// draw_each_inter_table_entry / draw_each_beaten_table_entry: entry a9 of the table, blue if it is the current one
// (GET_AUD), then draw_beaten_table_entry.
template <bool Inter>
bool each_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(each_row);
    r[A7] = L::HS_SIZE;
    r[A9] = r[A9] * L::HS_SIZE;
    r[A9] = gsp_add(c, r[A9], Inter ? L::INTER_TAB_ORIGIN : L::BEATEN_TAB_ORIGIN, 0);
    r[A8] = r[A9];
    r[A9] = (0x126u << 16) | 8;
    r[A10] = (0x13Bu << 16) | 10;
    r[A11] = a.gold;
    r[A0] = Inter ? eq::audit::AUD_INTER : eq::audit::AUD_BEATEN;
    r[A1] = read_game_counter(c, r[A0], a.bad_audit);
    r[A5] = rd_word(c, a.starting);
    gsp_sub(c, r[A5], r[A1], 0);
    if (r[A5] == r[A1]) {
        native::hit(each_current);
        r[A11] = a.blue;
    }
    r[A1] = Inter ? L::INTER_TAB_SELECT : L::BEATEN_TAB_SELECT;
    {
        const Frame f(c);
        if (!select_cmos_page(c)) return false;
    }
    r[A5] = a.copy_special;
    return beaten_entry(c);
}
} // namespace

namespace {
// JUDDER_SHADOW (a process): the title's shadow animated (setup_back_anim, JSRP ANIM_CROWD: it loops for ever).
int judder_shadow(gsp_t *c)
{
    native::hit(judder);
    c->r[A1] = a.shadow;
    {
        const Frame f(c);
        if (!setup_crowd_animation(c, c->r[A1])) return 1;
    }
    return start_crowd_animation(c, CrowdExit::score_shadow);
}

// hscore_colcyc / hscore_colcyc2: CYCLE_TABLE on colours 10-16 of BLUE / RUBYPAL every 3 ticks.
template <int Which>
bool colour_cycle(gsp_t *c)
{
    auto &r = c->r;
    native::hit(cycler);
    r[A8] = (10u << 16) | 7;
    r[A9] = Which ? a.ruby : a.blue_cycle;
    r[A10] = a.cycle_table[Which];
    r[A11] = 3;
    return create(c, eq::game::CYCPID, a.cycle);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
} // namespace

bool colour_cycle_blue(gsp_t *c) { return colour_cycle<0>(c); }
bool colour_cycle_ruby(gsp_t *c) { return colour_cycle<1>(c); }
bool draw_championship_row(gsp_t *c) { return beaten_entry(c); }
bool draw_tag_score_row(gsp_t *c) { return tag_entry(c); }
bool draw_pin_score_row(gsp_t *c) { return pin_entry(c); }
bool draw_streak_score_row(gsp_t *c) { return streak_entry(c); }
bool append_inter_row(gsp_t *c) { return each_entry<true>(c); }
bool append_world_row(gsp_t *c) { return each_entry<false>(c); }

void bind_score_rows(const Symbols &s)
{
    bind_text_render(s);
    bind_process_lists(s);
    a.buffer = s("message_buffer");
    a.work = s("work_buffer");
    a.ascii = s("message_ascii");
    a.space = s("mess_space_width");
    a.spacing = s("mess_spacing");
    a.ignore = s("IGNORE_CHAR_WIDTH");
    a.x = s("mess_cursx");
    a.y = s("mess_cursy");
    a.palette = s("message_palette");
    a.z = s("mess_z");
    a.starting = s("starting_num");
    a.not_blank = s("not_blank");
    a.copy_special = s("special_copy");
    a.copy_buffer = s("copy_string");
    a.bad_audit = s("BAD_AUD");
    a.font18 = s("font18_ascii");
    a.osgemd = s("osgemd_ascii");
    a.wsf14 = s("wsf14_ascii");
    a.score_pal = s("WGSF_W_P1");
    a.rank_pal = s("WSF_W_P");
    a.gold = s("GOLD");
    a.blue = s("BLUE");
    a.spear = s("SPEAR");
    a.initials_and = s("OSGEMD_AND");
    a.barbutt = s("BARBUTT");
    a.bar_pal = s("DPLT_R_P");
    a.names = s("WHICH_NAMES");
    a.croutons = s("which_crouton");
    a.icon_dot = s("OSGEMD_DOT");
    a.dot_text = s("dot");
    a.zero_text = s("zero");
    a.shadow = s("SHADOW_ANIM");
    a.cycle = s("CYCLE_TABLE");
    a.blue_cycle = s("BLUE");
    a.ruby = s("RUBYPAL");
    a.cycle_table[0] = s("COLTAB2");
    a.cycle_table[1] = s("COLTAB3");
}

bool register_high_score_rows(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_score_rows(s);
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"strip_white", [](gsp_t *c) { strip_white(c); return returns(c); }},
        {"val_to_dec_tenths_asc", entry<tenths_to_text>},
        {"draw_tag_table_entry", entry<draw_tag_score_row>},
        {"draw_pinspeed_table_entry", entry<draw_pin_score_row>},
        {"draw_winstreak_table_entry", entry<draw_streak_score_row>},
        {"draw_beaten_table_entry", entry<beaten_entry>},
        {"draw_each_inter_table_entry", entry<each_entry<true>>},
        {"draw_each_beaten_table_entry", entry<each_entry<false>>},
        {"hscore_colcyc", entry<colour_cycle<0>>},
        {"hscore_colcyc2", entry<colour_cycle<1>>},
    };
    const auto shadow = s("JUDDER_SHADOW");
    if (!error.empty()) return false;
    if (!register_native_entry(shadow, judder_shadow, "JUDDER_SHADOW")) {
        error = "cannot register JUDDER_SHADOW";
        return false;
    }
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

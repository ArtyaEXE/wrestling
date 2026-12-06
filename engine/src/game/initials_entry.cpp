// HSTD.ASM: the three high-score entry screens share one editor and two process sleeps.
#include "game/text_render.h"
#include "game/sound_effects.h"
#include "game/announcer_queue.h"
#include "game/decimal.h"
#include "game/game.h"
#include "game/high_scores.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game
{
bool resume_score_entry(gsp_t *c, uint32_t parent);  // score_tables.cpp

namespace
{

struct {
    uint32_t sleep, input_wake, finish_wake, entered, characters, directions, random, player;
    uint32_t id, line_spacing, spacing, x, x2, y, ascii, font, palette, ignore_width;
    uint32_t timers, buffer, print, print2, centered, streak[2], colors[2];
    uint32_t heading[2], prompt[4][2], time_suffix, cursor[2], highlight[2];
    uint32_t digits, five, white;
} a;

constexpr uint32_t text_id = eq::game::CLSNEUT | eq::game::TYPTEXT | 0xa3;
constexpr unsigned backspace = 28, end_key = 29;
enum class Screen { beaten, streak, fastest_pin };

native::Probe timer_created("initials: timer created"), timer_changed("initials: timer changed"),
    typed("initials: insert"), erased("initials: erase"), moved("initials: cursor moved"),
    repeated("initials: held stick"), finished("initials: finish"), replaced("initials: replacement");

// HSTD STRUCTPD: cursor object, highlight object, then player number.
uint32_t player(gsp_t *c) { return rd_word(c, c->r[A13] + eq::mproc::PDATA + 64); }

void save(gsp_t *c, uint32_t value)
{
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], value);
}

uint32_t restore(gsp_t *c)
{
    const auto value = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    return value;
}

// B3 and B5 in HSTD hold the digit object and ticks. PRCSLP only retains A8-A11;
// the original puts these two values and the three string pointers on the process stack.
struct Editor {
    uint32_t digit, ticks;
};

bool play(gsp_t *c, uint32_t sound, int depth = 3)
{
    // The assembly saves both timer registers on the system stack before calling triple_sound.
    return call_cpp<play_sound_effect>(c, {{A0, sound}}, depth);
}

bool show_timer(gsp_t *c, Editor &editor)
{
    auto &r = c->r;
    const auto pos = r[A9], hold = r[A10], first = r[A4], next = r[A5], last = r[A6];
    const uint32_t number = static_cast<int32_t>(editor.ticks) / 150;
    // HSTD pushes A0-A10 on the system stack during rendering. Preserve that depth for
    // callees whose random sequence depends on SP.
    if (!editor.digit) {
        native::hit(timer_created);
        r[B0] = a.white;
        if (!call_cpp<begin_world_palette_object>(c,
                  {{A0, (player(c) ? 362u : 123u) << 16},
                   {A1, 16u << 16},
                   {A2, a.five},
                   {A3, 304},
                   {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL},
                   {A5, text_id + player(c)},
                   {A6, 0},
                   {A7, 0}},
                  12))
            return false;
        editor.digit = r[A8];
        if (!play(c, 10, 14)) return false;
    }
    const uint32_t image = rd_long(c, a.digits + number * 32);
    if (rd_long(c, editor.digit + eq::display::OIMG) != image) {
        native::hit(timer_changed);
        r[A8] = editor.digit;
        r[A0] = image;
        r[A1] = rd_word(c, editor.digit + eq::display::OCTRL);
        {
            Frame frame(c);
            if (!change_image(c)) return false;
        }
        if (!play(c, 10, 14)) return false;
    }
    r[A4] = first;
    r[A5] = next;
    r[A6] = last;
    r[A9] = pos;
    r[A10] = hold;
    return true;
}

int close_entry(gsp_t *c, bool replace)
{
    auto &r = c->r;
    uint32_t value = rd_long(c, r[A4]);
    if (replace || !value) {
        native::hit(replaced);
        r[A0] = 6;
        draw_zero_to(c, r[A0]);
        value = rd_long(c, a.random + r[A0] * 32);
        wr_long(c, r[A4], value);
        write_raw(c, r[A4] + 32, 8, 0);
    }
    // A saved copy of the string occupies one system stack slot for both deletions and voices.
    delete_objects_by_id(c, text_id + 2 + player(c));
    delete_objects_by_id(c, text_id + player(c));
    if (value == ('T' << 16 | 'J' << 8 | 'M')) {
        if (!call_cpp<add_voice>(c, {{A0, 0x129u + (rd_word(c, eq::gsp::HCOUNT) & 1)}}, 2)) return 1;
    } else if (value == ('S' << 16 | 'M' << 8 | 'J')) {
        if (!call_cpp<add_voice>(c, {{A0, 0x214}}, 2)) return 1;
    }
    r[A0] = value;
    if (r[A6] - r[A4] == 24) {
        r[A9] = 'A' + rd_word(c, a.player + 16 * player(c));
        write_raw(c, r[A4] + 24, 8, r[A9]);
    }
    set_program_counter(c, restore(c)); // HSTD's RETP returns on the process stack.
    r[A7] = a.random;   // instruction following EXGPC
    resume_score_entry(c, program_counter(c));
    return 1;
}

int finish_wake(gsp_t *c)
{
    c->r[A6] = restore(c);
    c->r[A4] = restore(c);
    return close_entry(c, false);
}

int finish(gsp_t *c)
{
    native::hit(finished);
    inits_dirty(c);
    if (!c->z) return close_entry(c, true);
    if (!play(c, 0xcb + (player(c) != 0))) return 1;
    save(c, c->r[A4]);
    save(c, c->r[A6]);
    return sleep(c, a.sleep, 30, a.finish_wake);
}

int tick(gsp_t *c, Editor editor)
{
    if (static_cast<int32_t>(editor.ticks) <= 750 && !show_timer(c, editor)) return 1;
    if (!--editor.ticks) return finish(c);
    save(c, editor.ticks);
    save(c, editor.digit);
    for (auto reg : {A4, A5, A6})
        save(c, c->r[reg]);
    return sleep(c, a.sleep, 1, a.input_wake);
}

void preview(gsp_t *c)
{
    const auto ch = read_raw(c, a.characters + 8 * c->r[A9], 8);
    write_raw(c, c->r[A5], 8, ch);
    write_raw(c, c->r[A5] + 8, 8, 0);
}

bool press(gsp_t *c)
{
    auto &r = c->r;
    if (r[A9] == backspace) {
        if (r[A5] == r[A4]) return true;
        native::hit(erased);
        r[A5] -= 8;
        write_raw(c, r[A5], 8, 0);
        return call_cpp<initials_string>(c);
    }
    if (r[A5] == r[A6]) return true;
    native::hit(typed);
    preview(c);
    r[A5] += 8;
    if (!play(c, 0xb1) || !call_cpp<initials_string>(c)) return false;
    if (r[A5] != r[A6]) return true;
    r[A9] = end_key;
    return call_cpp<cursor_position>(c);
}

bool move(gsp_t *c, uint32_t stick)
{
    auto &r = c->r;
    const int step = static_cast<int16_t>(rd_word(c, a.directions + stick * 16));
    r[A9] = (static_cast<int>(r[A9]) + step + 30) % 30;
    if (step) {
        native::hit(moved);
        if (!play(c, 0xc7 + (player(c) != 0))) return false;
    }
    if (!call_cpp<cursor_position>(c)) return false;
    if (r[A9] == backspace || r[A9] == end_key)
        write_raw(c, r[A5], 8, 0);
    else if (r[A5] == r[A6])
        return true;
    else
        preview(c);
    return call_cpp<initials_string>(c);
}

int input_wake(gsp_t *c)
{
    auto &r = c->r;
    for (auto reg : {A6, A5, A4})
        r[reg] = restore(c);
    const auto digit = restore(c);
    const Editor editor{digit, restore(c)};
    r[A0] = player(c);
    get_but_val_down(c);
    if (r[A0]) {
        if (r[A9] == end_key) return finish(c);
        if (!press(c)) return 1;
    }
    if (static_cast<int32_t>(--r[A11]) > 0) return tick(c, editor);
    r[A0] = player(c);
    get_stick_val_down(c);
    if (r[A0]) {
        r[A10] = 30 - 8;
        r[A11] = 8;
    } else {
        if (--r[A10]) return tick(c, editor);
        native::hit(repeated);
        r[A0] = player(c);
        get_stick_val_cur(c);
        r[A10] = 10;
    }
    if (!move(c, r[A0])) return 1;
    return tick(c, editor);
}

bool print_left(gsp_t *c, uint32_t string)
{
    const Frame frame(c);
    return print_left_text(c, string);
}

bool message(gsp_t *c, uint32_t description)
{
    if (!call_cpp<setup_message>(c, {{A2, description}})) return false;
    wr_word(c, a.id, text_id + player(c));
    const auto method = rd_long(c, c->r[A2]);
    const auto string = c->r[A2] + 32;
    if (method == a.print || method == a.print2) {
        c->r[A2] = string;
        return print_left(c, method == a.print ? a.buffer : string);
    }
    if (method == a.centered) return call_cpp<print_centered_text>(c, {{A0, method}, {A2, string}, {A4, string}});
    return call(c, method, {{A0, method}, {A2, string}, {A4, string}});
}

bool score(gsp_t *c, Screen screen, unsigned side)
{
    if (screen == Screen::beaten) return true;
    if (screen == Screen::streak) {
        wr_word(c, a.ignore_width, 0);
        if (!message(c, a.prompt[3][side])) return false;
        wr_word(c, a.x, rd_word(c, a.x2) + 8);
        wr_word(c, a.spacing, 2);
        return call_cpp<format_decimal_text>(c, {{A0, rd_word(c, a.streak[side])}, {A1, 9999999}}) && call_cpp<copy_formatted_text>(c) &&
               print_left(c, a.buffer);
    }
    wr_long(c, a.ascii, a.font);
    wr_word(c, a.id, text_id + side);
    wr_long(c, a.palette, a.colors[side]);
    wr_word(c, a.y, 16);
    wr_word(c, a.x, side ? 270 : 35);
    const auto packed = rd_long(c, a.timers + side * 32);
    if (packed) c->c = 0;
    set_result_flags(c, c->r[A0] = unpack_decimal(packed, c->fs[1]));
    if (!call_cpp<tenths_to_text>(c)) return false;
    wr_word(c, a.ignore_width, 0);
    wr_word(c, a.spacing, 0);
    if (!print_left(c, a.buffer)) return false;
    wr_word(c, a.x, rd_word(c, a.x2) + 6);
    return print_left(c, a.time_suffix);
}

template <Screen screen> int begin(gsp_t *c)
{
    auto &r = c->r;
    const unsigned side = player(c) != 0;
    if (!score(c, screen, side)) return 1;
    const auto first = a.entered + side * 48;
    const auto limit = first + (screen == Screen::beaten ? 5 : 3) * 8;
    wr_long(c, first, 0);
    wr_word(c, first + 24, 0);
    if (!message(c, a.heading[side])) return 1;
    wr_word(c, a.line_spacing, 13);
    if (!message(c, a.prompt[static_cast<unsigned>(screen)][side]) || !call_cpp<letter_grid>(c) ||
        !call_cpp<begin_table_object>(c, {{A0, a.cursor[side]}}))
        return 1;
    auto obj = r[A8];
    wr_long(c, obj + eq::display::ODOFF, 0);
    wr_word(c, obj + eq::display::OCONST, 0x101);
    wr_word(c, obj + eq::display::OSIZEX, 18);
    wr_word(c, obj + eq::display::OSIZEY, 18);
    wr_long(c, r[A13] + eq::mproc::PDATA, obj);
    if (!call_cpp<begin_table_object>(c, {{A0, a.highlight[side]}})) return 1;
    wr_long(c, r[A13] + eq::mproc::PDATA + 32, r[A8]);
    r[A9] = 0;
    if (!call_cpp<cursor_position>(c)) return 1;
    r[A4] = r[A5] = first;
    r[A6] = limit;
    wr_word(c, first, 'A');
    if (!call_cpp<initials_string>(c)) return 1;
    r[A11] = 0;
    return tick(c, {0, 1792});
}
} // namespace

int enter_score_initials(gsp_t *c, uint32_t address)
{
    set_program_counter(c, address);
    const auto *entry = find_native_entry(address);
    if (!entry) return 1;
    if (entry->fn == begin<Screen::beaten>) return begin<Screen::beaten>(c);
    if (entry->fn == begin<Screen::streak>) return begin<Screen::streak>(c);
    if (entry->fn == begin<Screen::fastest_pin>) return begin<Screen::fastest_pin>(c);
    return 1;
}

bool register_initials_entry(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_voice_queue(s);
    bind_object_lists(s);
    bind_score_tables(s);
    a = {s("PRCSLP"),
         s("HSTD::no_need_for_timer.wake"),
         s("HSTD::select_set.wake"),
         s("entered_inits"),
         s("__blk301#init_table2"),
         s("__blk301#joytab"),
         s("__blk301#random_initials"),
         s("which_player"),
         s("mess_objid"),
         s("mess_line_spacing"),
         s("mess_spacing"),
         s("mess_cursx"),
         s("mess_cursx2"),
         s("mess_cursy"),
         s("message_ascii"),
         s("font9A_ascii"),
         s("message_palette"),
         s("IGNORE_CHAR_WIDTH"),
         s("MATCH_TIMERS"),
         s("message_buffer"),
         s("print_string"),
         s("print_string2"),
         s("print_string_C2"),
         {s("p1oldwinstreak"), s("p2oldwinstreak")},
         {s("FNT9WHT2P"), s("FNT9RED_P")},
         {s("__blk301#enterinita_mess"), s("__blk301#enterinitb_mess")},
         {{s("__blk301#enterinit5_mes"), s("__blk301#enterinit6_mes")},
          {s("__blk301#enterinit1_mes"), s("__blk301#enterinit2_mes")},
          {s("__blk301#enterinit3_mes"), s("__blk301#enterinit4_mes")},
          {s("__blk301#enterinit7_mes"), s("__blk301#enterinit8_mes")}},
         s("__blk301#enterinit9_mes"),
         {s("__blk301#cursor"), s("__blk301#cursor2")},
         {s("__blk301#hilite1"), s("__blk301#hilite2")},
         s("digits_tbl"),
         s("FNT9_5"),
         s("FNT9WHT_P")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {{s("enter_initials_beaten"), begin<Screen::beaten>},
                                                          {s("enter_initials_streak"), begin<Screen::streak>},
                                                          {s("enter_initials_top_20"), begin<Screen::fastest_pin>},
                                                          {a.input_wake, input_wake},
                                                          {a.finish_wake, finish_wake}};
    if (!error.empty()) return false;
    for (const auto &[address, function] : entries) {
        if (!register_native_entry(address, function, "high score: initials entry")) {
            error = "cannot register high-score initials entry";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

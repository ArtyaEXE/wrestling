// HSTD.ASM: the initials entry's letter grid and cursor, the dirty word check, and the high score tables: where a
// score lands (CHECK_SCORE, FIND_*_TABLE_LEVEL), adding an entry, the beaten wrestlers' table (sorted by icons,
// one entry per player's initials), then the entry process (do_entry ... SPECIAL_ENTRY). The CMOS table access
// uses the same row format and validation as the startup score screen.
#include "game/text_render.h"
#include "game/palette.h"
#include "game/sound_effects.h"
#include "game/high_scores.h"
#include "game/decimal.h"
#include "game/cmos.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
void publish_score_validation(gsp_t *c, uint32_t descriptor, const ScoreValidation &result)
{
    c->r[A8] = descriptor;
    c->r[A9] = result.base;
    c->r[A10] = result.last;
    c->r[A2] = result.pass;
    if (result.valid) gsp_sub(c, result.index, result.last, 0);
    else set_result_flags(c, result.pass);
    c->c = !result.valid;
}

bool validate_score_table(gsp_t *c, uint32_t descriptor, uint32_t bad_audit)
{
    const auto result = repair_score_table(c, descriptor, bad_audit);
    publish_score_validation(c, descriptor, result);
    return result.valid;
}
namespace {
namespace D = eq::display;
constexpr uint32_t kInits = 64, kNumInits = 5, kVisible = 48, kSpace = 0x20, kBlock = 18;
// STRUCTPD: cursor image, highlight image, stick, table, entry routine, level routine, audit
constexpr uint32_t kCursor = 0, kHilite = 32, kStick = 64, kTable = 80, kEntry = 112, kLevel = 144, kAudit = 176;

struct {
    uint32_t dirty_words, grid_letters, font9, dot, yellow, where, objid,
        current[2], bad_audit,
        beaten, inter, tag, auto_init, entered, howard, red, white, red_table,
        white_table, cycle, high_level, low_level, after_entry, sucide;
} a;

native::Probe dirty("are_inits_dirty: a dirty word"), clean("are_inits_dirty: clean"), cursor("new_cursor_pos"),
    cursor_dot("new_cursor_pos: no letter image"), init_string("print_init_string"), grid("draw_letter_grid"),
    grid_row("draw_letter_grid: next row"), score_check("CHECK_SCORE"), score_last("CHECK_SCORE: the last place"),
    level_high("FIND_HIGH_TABLE_LEVEL"), level_low("FIND_LOW_TABLE_LEVEL"), level_none("FIND_*_TABLE_LEVEL: no place"),
    level_bad("FIND_*_TABLE_LEVEL: table not valid"), icons("TEST_NUM_ICON"), sort("SORT_BEATEN_TABLE"),
    sort_move("SORT_BEATEN_TABLE: moves up"), compare("COMPARE_INITIALS"), compare_match("COMPARE_INITS: matched"),
    compare_bad("COMPARE_INITIALS: table not valid"), special_add("SPECIAL_ADD_ENTRY"),
    special_new("SPECIAL_ADD_ENTRY: new initials at the end"), tag_add("TAG_ENTRY"), tag_miss("TAG_ENTRY: no place"),
    add("ADD_ENTRY"), add_miss("ADD_ENTRY: no place"), copied("COPY_DOWN_LOOP: an entry moved down"),
    blank_initial("COPY_DONE: a blank initial"), letter_ok("VERIFY_LETTER: ok"), letter_bad("VERIFY_LETTER: bad"),
    cycling("do_that_cycle"), entry_bcd("do_entry"), entry_made("do_entry_time: made a table"),
    entry_missed("do_entry_time: missed"), entry_tag_retry("do_entry_time: tag table anyway"),
    entering("SPECIAL_ENTRY: enter initials"), entered_already("SPECIAL_ENTRY: initials already entered"),
    added_special("SPECIAL_ENTRY: beaten table"), added_tag("SPECIAL_ENTRY: tag table"),
    added_normal("SPECIAL_ENTRY: other tables");

bool read_descriptor(gsp_t *c)
{
    c->r[A9] = rd_long(c, c->r[A8]);
    c->r[A10] = rd_word(c, c->r[A8] + 32);
    set_result_flags(c, rd_word(c, c->r[A8] + 64));
    return true;
}

bool validate_rows(gsp_t *c, bool &valid)
{
    valid = validate_score_table(c, c->r[A8], a.bad_audit);
    return true;
}

uint32_t score_row(gsp_t *c, uint32_t index)
{
    return c->r[A9] + (index <= c->r[A10] ? index * eq::link::HS_SIZE : 0);
}

bool point_at_score(gsp_t *c)
{
    c->r[A7] = score_row(c, c->r[A0]);
    set_result_flags(c, c->r[A7]);
    c->c = 0;
    return true;
}

template<bool Write> bool score_value(gsp_t *c)
{
    const auto index = c->r[A0], saved = c->r[A7];
    c->r[A7] = score_row(c, index);
    if constexpr (Write) {
        c->r[A0] = c->r[A4];
        write_cmos(c, CmosSize::long_word);
    } else {
        read_cmos(c, CmosSize::long_word);
        c->r[A1] = c->r[A0];
        set_result_flags(c, c->r[A1]);
    }
    c->r[A0] = index;
    c->r[A7] = saved;
    return true;
}

bool copy_score_row(gsp_t *c)
{
    const auto from = score_row(c, c->r[A2]), to = score_row(c, c->r[A3]);
    for (unsigned offset = 0; offset < eq::link::HS_SIZE; offset += eq::link::C_BYTE_SIZE) {
        const auto value = read_raw(c, from + offset, 8);
        wr_word(c, eq::sys::CMOSWE, value);
        write_raw(c, to + offset, 8, value);
    }
    set_result_flags(c, to + eq::link::HS_SIZE);
    c->c = 0;
    return true;
}

bool finish_score_row(gsp_t *c)
{
    const auto row = score_row(c, c->r[A0]);
    c->r[A1] = store_score_checksum(c, row);
    set_result_flags(c, c->r[A1]);
    return true;
}

bool fetch_placing(gsp_t *c)
{
    c->r[A1] = read_game_counter(c, c->r[A0], a.bad_audit);
    return true;
}

bool set_placing(gsp_t *c)
{
    wr_word(c, a.bad_audit, 0);
    store_game_counter(c, c->r[A0], c->r[A1], 0);
    return true;
}

uint32_t pdata(gsp_t *c, uint32_t field, bool word)
{
    const auto at = c->r[A13] + eq::mproc::PDATA + field;
    return word ? rd_word(c, at) : rd_long(c, at);
}

// MMTM SP / MMFM SP (the first register highest) and PUSH / PULL of one (field 1), through the stack's memory.
template <int... Regs>
void push_sp(gsp_t *c)
{
    for (int reg : {Regs...}) {
        set_stack_pointer(c, stack_pointer(c) - 32);
        wr_long(c, stack_pointer(c), c->r[reg]);
    }
}
template <int... Regs>
void pull_sp(gsp_t *c)
{
    constexpr int regs[] = {Regs...};
    for (int i = static_cast<int>(sizeof...(Regs)) - 1; i >= 0; --i) {
        c->r[regs[i]] = rd_long(c, stack_pointer(c));
        set_stack_pointer(c, stack_pointer(c) + 32);
    }
}

// The centre of a grid letter in its 18-pixel box.
void centre_in_box(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = gsp_sra(c, gsp_sub(c, rd_word(c, r[A8] + D::OSIZEX), kBlock, 0), 1);
    wr_word(c, r[A8] + D::ODXOFF, r[A14]);
    r[A14] = gsp_sra(c, gsp_sub(c, rd_word(c, r[A8] + D::OSIZEY), kBlock, 0), 1);
    wr_word(c, r[A8] + D::ODYOFF, r[A14]);
}

// The image of a letter (byte at `at`) in font9, a dot if it has none.
uint32_t letter_image(gsp_t *c, uint32_t at, bool &none)
{
    const auto ch = gsp_sext(read_raw(c, at, 8), 8);
    const auto image = load_field(c, gsp_add(c, gsp_sll(c, ch, 5), a.font9, 0), 1);
    set_result_flags(c, image);
    none = !image;
    return none ? a.dot : image;
}
} // namespace

// are_inits_dirty: Z clear if a word of #dw_table hides in string a4 (each start, 5 bits a letter; space, '!' and
// 0x19 skipped). a0-a2, a4-a6 kept; a14 trashed.
bool inits_dirty_value(gsp_t *c)
{
    auto &r = c->r;
    push_sp<A0, A1, A2, A4, A5, A6>(c);
    r[A6] = gsp_sub(c, r[A4], 8, 0);
    bool found = false;
    for (;;) {
        r[A6] = gsp_add(c, r[A6], 8, 0);
        r[A4] = r[A6];
        r[A2] = gsp_sext(read_raw(c, r[A6], 8), 8);
        if (!r[A2]) break;
        r[A1] = 0;
        for (;;) {
            r[A2] = gsp_sext(read_raw(c, r[A4], 8), 8);
            if (!r[A2]) break;
            if (r[A2] != 0x20 && r[A2] != 0x21 && r[A2] != 0x19) {
                r[A1] = gsp_sll(c, r[A1], 5);
                r[A2] = gsp_sub(c, r[A2], 0x40, 0) & 0x1F;
                r[A1] |= r[A2];
                // #check_it (CALLR, PUSH a4)
                set_stack_pointer(c, stack_pointer(c) - 32);
                save_register(c, r[A4]);
                r[A4] = a.dirty_words;
                r[A0] = 0;
                for (;;) {
                    r[A5] = load_field(c, r[A4], 1);
                    r[A4] += c->fs[1];
                    if (!r[A5]) break;
                    if (r[A1] == r[A5]) {
                        found = true;
                        break;
                    }
                }
                if (found) {
                    // PULL a4,a14 takes the saved a4 and CALLR's return: back out of both.
                    r[A14] = restore_register(c);
                    set_stack_pointer(c, stack_pointer(c) + 32);
                    break;
                }
                r[A4] = restore_register(c);
                set_stack_pointer(c, stack_pointer(c) + 32);
            }
            r[A4] = gsp_add(c, r[A4], 8, 0);
        }
        if (found) break;
    }
    native::hit(found ? dirty : clean);
    r[A0] = found ? 1 : 0;
    set_result_flags(c, r[A0]);
    pull_sp<A0, A1, A2, A4, A5, A6>(c);
    return found;
}

void inits_dirty(gsp_t *c) { inits_dirty_value(c); }

// new_cursor_pos: the cursor and highlight on letter a9 of the grid (5 a row), the highlight its letter, yellow,
// centred.
bool cursor_position(gsp_t *c)
{
    auto &r = c->r;
    native::hit(cursor);
    r[A0] = 5;
    r[A1] = r[A9] % 5;
    r[A0] = kBlock;
    r[A1] *= kBlock;
    r[A3] = gsp_add(c, gsp_sll(c, pdata(c, kStick, true), 6), a.where, 0);
    r[A14] = rd_word(c, r[A3] + 0x10);
    r[A1] = gsp_add(c, r[A1], r[A14], 0);
    for (auto image : {kCursor, kHilite}) {
        r[A8] = pdata(c, image, false);
        wr_word(c, r[A8] + D::OXPOS, r[A1]);
    }
    r[A2] = 5;
    r[A1] = r[A9] / 5;
    r[A0] = kBlock;
    r[A1] *= kBlock;
    r[A14] = rd_word(c, r[A3] + 0x30);
    r[A1] = gsp_add(c, r[A1], r[A14], 0);
    for (auto image : {kCursor, kHilite}) {
        r[A8] = pdata(c, image, false);
        wr_word(c, r[A8] + D::OYPOS, r[A1]);
    }
    bool none = false;
    r[A0] = letter_image(c, gsp_add(c, gsp_sla(c, r[A9], 3), a.grid_letters, 0), none);
    if (none) native::hit(cursor_dot);
    r[A8] = pdata(c, kHilite, false);
    if (!call_cpp<replace_sprite_image>(c)) return false;
    const auto color = load_palette_color(c, a.yellow);
    wr_word(c, r[A8] + D::OPAL, color);
    centre_in_box(c);
    return true;
}

// print_init_string: the player's initials so far (a4) centred under the grid, the old ones deleted (all kept).
bool initials_string(gsp_t *c)
{
    auto &r = c->r;
    native::hit(init_string);
    const auto b5 = r[B0 + 5], b3 = r[B0 + 3];
    save_register(c, b5);
    save_register(c, b3);
    push_sp<A0, A1, A2, A3, A4, A5, A6, A7, A8>(c);
    save_register(c, r[A4]);
    r[A0] = gsp_add(c, pdata(c, kStick, true), eq::game::CLSNEUT | eq::game::TYPTEXT | 0xA5, 0);
    {
        const Frame f(c);
        delete_objects_by_id(c, r[A0]);
    }
    r[A2] = a.current[0];
    r[A3] = pdata(c, kStick, true);
    set_result_flags(c, r[A3]);
    if (r[A3] != 0) r[A2] = a.current[1];
    if (!call_cpp<setup_message>(c)) return false;
    r[A0] = gsp_add(c, pdata(c, kStick, true), eq::game::CLSNEUT | eq::game::TYPTEXT | 0xA5, 0);
    wr_word(c, a.objid, r[A0]);
    r[A4] = restore_register(c);
    if (!call_cpp<print_centered_text>(c)) return false;
    pull_sp<A0, A1, A2, A3, A4, A5, A6, A7, A8>(c);
    r[B0 + 3] = restore_register(c);
    r[B0 + 5] = restore_register(c);
    return true;
}

// draw_letter_grid: the 30 letters of #init_table1, 5 a row, at the player's WHERE_BLOCK, yellow, centred.
bool letter_grid(gsp_t *c)
{
    auto &r = c->r;
    native::hit(grid);
    r[A11] = load_palette_color(c, a.yellow);
    r[A1] = gsp_add(c, gsp_sll(c, pdata(c, kStick, true), 6), a.where, 0);
    r[A0] = load_field(c, r[A1], 1);
    r[A1] += c->fs[1];
    r[A1] = load_field(c, r[A1], 1);
    r[B0 + 2] = gsp_sub(c, r[A0], kBlock << 16, 0);
    r[A9] = a.grid_letters;
    r[A10] = 30;
    for (;;) {
        bool none = false;
        r[A2] = letter_image(c, r[A9], none);
        r[A9] += 8;
        r[A3] = 0;
        r[A4] = eq::sys::DMAWNZ;
        r[A5] = gsp_add(c, pdata(c, kStick, true), eq::game::CLSNEUT | eq::game::TYPTEXT | 0xA3, 0);
        r[A6] = r[A7] = 0;
        save_register(c, r[A0]);
        save_register(c, r[A1]);
        r[B0] = a.yellow;
        if (!call_cpp<begin_palette_object>(c)) return false;
        r[A1] = restore_register(c);
        r[A0] = restore_register(c);
        wr_word(c, r[A8] + D::OPAL, r[A11]);
        centre_in_box(c);
        r[A10] = gsp_sub(c, r[A10], 1, 0);
        if (r[A10] == 0) return true;
        r[A7] = 5;
        r[A6] = r[A10] % 5;
        set_result_flags(c, r[A6]);
        if (r[A6] == 0) {
            native::hit(grid_row);
            r[A0] = r[B0 + 2];
            r[A1] = gsp_add(c, r[A1], kBlock << 16, 0);
        }
        r[A0] = gsp_add(c, r[A0], kBlock << 16, 0);
    }
}

// FIND_HIGH_TABLE_LEVEL / FIND_LOW_TABLE_LEVEL: a0 the place score a0 takes in table a8 (1 the top: the first
// it beats / is under), 0 if none; Z by it. a1-a3 kept.
template <bool High>
bool table_level(gsp_t *c)
{
    auto &r = c->r;
    native::hit(High ? level_high : level_low);
    push_sp<A1, A2, A3>(c);
    bool valid = false;
    if (!call_cpp<read_descriptor>(c) || !call_cpp<validate_rows, bool&>(c, {}, 1, valid)) return false;
    bool found = false;
    if (!valid) native::hit(level_bad);
    else {
        r[A2] = r[A0];
        r[A0] = 1;
        for (;;) {
            if (!call_cpp<score_value<false>>(c)) return false;
            gsp_sub(c, r[A2], r[A1], 0);
            const bool ranks = High ? static_cast<int32_t>(r[A2]) >= static_cast<int32_t>(r[A1])
                                    : r[A2] < r[A1];
            if (ranks) {
                found = true;
                break;
            }
            r[A0] = gsp_add(c, r[A0], 1, 0);
            gsp_sub(c, r[A0], r[A10], 0);
            if (r[A0] > r[A10]) break;
        }
    }
    if (!found) {
        native::hit(level_none);
        r[A0] = 0;
    }
    set_result_flags(c, r[A0]);
    pull_sp<A1, A2, A3>(c);
    return true;
}

// CHECK_SCORE: a0 the place score a0 takes (the process's level routine), 0 for the last visible place or none.
bool check_score(gsp_t *c)
{
    auto &r = c->r;
    native::hit(score_check);
    push_sp<A1, A3, A9, A10>(c);
    r[A3] = r[A0];
    r[A10] = pdata(c, kLevel, false);
    bool ok;
    if (r[A10] == a.low_level) ok = call_cpp<table_level<false>>(c);
    else if (r[A10] == a.high_level) ok = call_cpp<table_level<true>>(c);
    else ok = call(c, r[A10]);
    if (!ok) return false;
    if (r[A0] != 0) {
        r[A1] = rd_word(c, r[A8] + kVisible);
        gsp_sub(c, r[A0], r[A1], 0);
        if (!(r[A0] < r[A1])) {
            native::hit(score_last);
            r[A0] = 0;
        }
    }
    set_result_flags(c, r[A0]);
    pull_sp<A1, A3, A9, A10>(c);
    return true;
}

namespace {
// TEST_NUM_ICON: a3 the number of wrestlers beaten (the low bit of each nybble) in entry a0's score (a1 kept).
bool count_icons(gsp_t *c)
{
    auto &r = c->r;
    native::hit(icons);
    save_register(c, r[A1]);
    if (!call_cpp<score_value<false>>(c)) return false;
    r[A3] = 0;
    r[A4] = 8;
    do {
        const bool icon = (r[A1] & 1) != 0;
        r[A1] = gsp_srl(c, r[A1], 1);
        if (icon) r[A3] = gsp_add(c, r[A3], 1, 0);
        r[A1] = gsp_srl(c, r[A1], 3);
    } while (--r[A4]);
    r[A1] = restore_register(c);
    return true;
}

bool audit_place(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = r[A0];
    r[A0] = pdata(c, kAudit, true);
    return set_placing(c);
}

// COPY_DONE ... DIDNT_MAKE_IT: score a4 and the initials at a1 into entry a0, its checksum; carry clear. Then the
// eight registers of the MMTM back.
bool store_entry(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<score_value<true>>(c) || !call_cpp<point_at_score>(c)) return false;
    r[A7] = gsp_add(c, r[A7], kInits, 0);
    r[A2] = kNumInits;
    push_sp<A0>(c);
    do {
        r[A0] = gsp_sext(read_raw(c, r[A1], 8), 8);
        set_result_flags(c, r[A0]);
        if (r[A0] == 0) {
            native::hit(blank_initial);
            r[A0] = kSpace;
        }
        write_cmos(c, CmosSize::byte, true);
        r[A1] = gsp_add(c, r[A1], 8, 0);
    } while (--r[A2]);
    pull_sp<A0>(c);
    if (!call_cpp<finish_score_row>(c)) return false;
    c->c = 0;
    pull_sp<A0, A1, A2, A3, A4, A7, A9, A10>(c);
    return true;
}

// COPY_DOWN_LOOP: the entries from a3 up to place a0 moved down one, then COPY_DONE.
bool copy_down(gsp_t *c)
{
    auto &r = c->r;
    for (;;) {
        r[A2] = gsp_sub(c, r[A3], 1, 0);
        gsp_sub(c, r[A2], r[A0], 0);
        if (r[A2] < r[A0]) break;
        native::hit(copied);
        if (!call_cpp<copy_score_row>(c)) return false;
        r[A3] = gsp_sub(c, r[A3], 1, 0);
    }
    return store_entry(c);
}

// COMPARE_INITS: carry clear if entry a0's initials are those at a1 (blanks as spaces, also written back); then
// the entry's score ORed into a4.
bool compare_inits(gsp_t *c, bool &matched)
{
    auto &r = c->r;
    save_register(c, r[A0]);
    r[A6] = r[A1];
    if (!call_cpp<point_at_score>(c)) return false;
    r[A7] = gsp_add(c, r[A7], kInits, 0);
    r[A2] = kNumInits;
    do {
        read_cmos(c, CmosSize::byte, true);
        r[A5] = r[A0];
        set_result_flags(c, r[A5]);
        if (r[A5] == 0) r[A5] = kSpace;
        r[A11] = gsp_sext(read_raw(c, r[A6], 8), 8);
        set_result_flags(c, r[A11]);
        if (r[A11] == 0) {
            r[A11] = kSpace;
            write_raw(c, r[A6], 8, r[A11]);
        }
        gsp_sub(c, r[A11], r[A5], 0);
        if (r[A11] != r[A5]) {
            r[A0] = restore_register(c);
            matched = false;
            c->c = 1;
            return true;
        }
        r[A6] = gsp_add(c, r[A6], 8, 0);
    } while (--r[A2]);
    native::hit(compare_match);
    r[A0] = restore_register(c);
    if (!call_cpp<score_value<false>>(c)) return false;
    r[A4] |= r[A1];
    set_result_flags(c, r[A4]);
    matched = true;
    c->c = 0;
    return true;
}

// COMPARE_INITIALS: a0 the entry with initials a1 (0 none, -1 the table not valid); Z / N by it.
bool compare_initials(gsp_t *c)
{
    auto &r = c->r;
    native::hit(compare);
    r[A0] = 1;
    bool valid = false;
    if (!call_cpp<validate_rows, bool&>(c, {}, 1, valid)) return false;
    if (!valid) {
        native::hit(compare_bad);
        r[A0] = 0xFFFFFFFFu;
        set_result_flags(c, r[A0]);
        return true;
    }
    for (;;) {
        bool matched = false;
        {
            const Frame f(c);
            if (!compare_inits(c, matched)) return false;
        }
        if (matched) break;
        r[A0] = gsp_add(c, r[A0], 1, 0);
        gsp_sub(c, r[A0], r[A10], 0);
        if (r[A0] == r[A10]) {
            r[A0] = 0;
            break;
        }
    }
    set_result_flags(c, r[A0]);
    return true;
}
} // namespace

// ADD_ENTRY / TAG_ENTRY: score a0 with initials a1 into table a8 at its place (TAG_ENTRY: place 17 if none).
template <bool Tag>
bool add_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(Tag ? tag_add : add);
    push_sp<A0, A1, A2, A3, A4, A7, A9, A10>(c);
    if (!call_cpp<read_descriptor>(c)) return false;
    r[A4] = r[A0];
    r[A2] = 0;
    {
        const Frame f(c);
        if (!check_score(c)) return false;
    }
    const bool missed = r[A0] == 0;
    c->c = 1;
    if (missed) {
        native::hit(Tag ? tag_miss : add_miss);
        if (!Tag) {
            pull_sp<A0, A1, A2, A3, A4, A7, A9, A10>(c);
            return true;
        }
        r[A0] = 17;
    }
    r[A3] = r[A10];
    return copy_down(c);
}

// SPECIAL_ADD_ENTRY: the beaten table keeps one entry per initials: their entry gets the score's icons ORed in,
// or new initials go at the end.
bool special_add_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(special_add);
    push_sp<A0, A1, A2, A3, A4, A7, A9, A10>(c);
    if (!call_cpp<read_descriptor>(c)) return false;
    r[A4] = r[A0];
    save_register(c, r[A1]);
    {
        const Frame f(c);
        if (!compare_initials(c)) return false;
    }
    if (r[A0] == 0) {
        if ((r[A0] >> 31) != 0) {
            // DIDNT_MAKE_IT with a1 still pushed, as the original.
            pull_sp<A0, A1, A2, A3, A4, A7, A9, A10>(c);
            return true;
        }
        native::hit(special_new);
        r[A0] = r[A10];
    }
    save_register(c, r[A0]);
    if (!audit_place(c)) return false;
    r[A0] = restore_register(c);
    r[A1] = restore_register(c);
    r[A3] = r[A10];
    c->c = 1;
    return store_entry(c);
}

// SORT_BEATEN_TABLE: the entry just changed (its audit) moved up above those with fewer wrestlers beaten.
bool sort_beaten(gsp_t *c)
{
    auto &r = c->r;
    native::hit(sort);
    save_register(c, r[A1]);
    r[A8] = pdata(c, kTable, false);
    if (!call_cpp<read_descriptor>(c) || !call_cpp<fetch_placing>(c, {{A0, pdata(c, kAudit, true)}})) return false;
    r[A0] = r[A1];
    r[A1] = restore_register(c);
    r[A6] = r[A0];
    {
        const Frame f(c);
        if (!count_icons(c)) return false;
    }
    r[A5] = r[A3];
    r[A0] = 1;
    r[A10] = eq::hstd_asm::BEATEN_TAB_ENTRIES;
    for (;;) {
        {
            const Frame f(c);
            if (!count_icons(c)) return false;
        }
        gsp_sub(c, r[A5], r[A3], 0);
        if (static_cast<int32_t>(r[A5]) >= static_cast<int32_t>(r[A3])) break;
        r[A0] = gsp_add(c, r[A0], 1, 0);
        if (!--r[A10]) return true;
    }
    gsp_sub(c, r[A6], r[A0], 0);
    if (r[A6] == r[A0]) return true;
    native::hit(sort_move);
    r[A10] = r[A6];
    r[A3] = r[A10];
    r[A8] = pdata(c, kTable, false);
    if (!call_cpp<read_descriptor>(c)) return false;
    save_register(c, r[A0]);
    save_register(c, r[A1]);
    if (!call_cpp<fetch_placing>(c, {{A0, pdata(c, kAudit, true)}})) return false;
    r[A0] = r[A1];
    if (!call_cpp<score_value<false>>(c)) return false;
    r[A4] = r[A1];
    r[A1] = restore_register(c);
    r[A0] = restore_register(c);
    save_register(c, r[A0]);
    save_register(c, r[A1]);
    r[A1] = r[A0];
    r[A0] = pdata(c, kAudit, true);
    set_placing(c);
    r[A1] = restore_register(c);
    r[A0] = restore_register(c);
    push_sp<A0, A1, A2, A3, A4, A7, A9, A10>(c);
    return copy_down(c);
}

// VERIFY_LETTER: carry clear for A-Z, space, '.', '!', '%' and '?'.
void verify_letter(gsp_t *c)
{
    auto &r = c->r;
    r[A0] &= 0xFF;
    for (uint32_t ok : {uint32_t('.'), uint32_t('!'), uint32_t('%'), uint32_t('?'), kSpace}) {
        gsp_sub(c, r[A0], ok, 0);
        if (r[A0] == ok) {
            native::hit(letter_ok);
            c->c = 0;
            return;
        }
    }
    gsp_sub(c, r[A0], 'A', 0);
    bool bad = r[A0] < uint32_t('A');
    if (!bad) {
        gsp_sub(c, r[A0], 'Z', 0);
        bad = r[A0] > uint32_t('Z');
    }
    native::hit(bad ? letter_bad : letter_ok);
    c->c = bad;
}

namespace {
// The entry process's end: the colour cyclers off, DIE.
int entry_done(gsp_t *c)
{
    if (!call_cpp<remove_masked_processes>(c, {{A0, eq::game::CYCPID}, {A1, 0xFFFFFFFFu}})) return 1;
    return die(c, a.sucide);
}

// NO_NEED_TO_ENTER: score a9 with initials a1 into the process's table.
int add_to_table(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = r[A9];
    r[A8] = pdata(c, kTable, false);
    bool ok;
    const Frame f(c);
    if (r[A8] == a.beaten || r[A8] == a.inter) {
        native::hit(added_special);
        ok = special_add_entry(c) && sort_beaten(c);
    } else if (r[A8] == a.tag) {
        native::hit(added_tag);
        ok = add_entry<true>(c);
    } else {
        native::hit(added_normal);
        ok = add_entry<false>(c);
    }
    if (!ok) return 1;
    return 0;
}

uint32_t entered_initials(gsp_t *c)
{
    const auto stick = pdata(c, kStick, true);
    return gsp_add(c, (stick << 5) + (stick << 4), a.entered, 0);
}

// SPECIAL_ENTRY: initials already entered this game (entered_inits) go straight in; otherwise Howard speaks and
// the process's entry screen (JSRP) gets them.
int special_entry(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = 1;
    wr_word(c, a.auto_init, 1);
    r[A1] = entered_initials(c);
    r[A0] = load_field(c, r[A1], 1);
    if (r[A0]) {
        native::hit(entered_already);
        if (add_to_table(c)) return 1;
        return entry_done(c);
    }
    native::hit(entering);
    r[A14] = 0;
    wr_word(c, a.auto_init, 0);
    if (!create(c, 0, a.howard)) return 1;
    c->r[A12] -= c->fs[1];
    store_field(c, r[A12], 1, r[A9]);
    r[A1] = pdata(c, kEntry, false);
    r[A7] = a.after_entry;
    r[A12] -= 32;
    wr_long(c, r[A12], r[A7]);
    return enter_score_initials(c, r[A1]);
}

// do_entry_time: score a9 against the process's table; made it: the audit, then SPECIAL_ENTRY.
int entry_time(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = r[A9];
    r[A3] = 0;
    r[A8] = pdata(c, kTable, false);
    {
        const Frame f(c);
        if (!check_score(c)) return 1;
    }
    if (r[A0] == 0) {
        r[A0] = 17;
        r[A8] = pdata(c, kTable, false);
        if (r[A8] != a.tag) {
            native::hit(entry_missed);
            return entry_done(c);
        }
        native::hit(entry_tag_retry);
    } else
        native::hit(entry_made);
    if (!audit_place(c)) return 1;
    return special_entry(c);
}

// do_entry: the score (a9) in BCD first.
int entry_score(gsp_t *c)
{
    native::hit(entry_bcd);
    c->c = 0;
    set_result_flags(c, c->r[A0] = pack_decimal(c->r[A9]));
    c->r[A9] = c->r[A0];
    return entry_time(c);
}

} // namespace

// do_that_cycle: the entry screen's colour cyclers.
bool cycle_colours(gsp_t *c)
{
    auto &r = c->r;
    native::hit(cycling);
    for (int i = 0; i < 2; ++i) {
        r[A8] = (2u << 16) | 1;
        r[A9] = i ? a.white : a.red;
        r[A10] = i ? a.white_table : a.red_table;
        r[A11] = 6;
        if (!create(c, eq::game::CYCPID, a.cycle)) return false;
    }
    const Frame f(c);
    return colour_cycle_blue(c) && colour_cycle_ruby(c);
}

// The entry screen's RETP into SPECIAL_ENTRY: PULLP a9, the sound, then the table.
bool resume_score_entry(gsp_t *c, uint32_t parent)
{
    auto &r = c->r;
    if (!a.after_entry || parent != a.after_entry) return false;
    r[A9] = load_field(c, r[A12], 1);
    r[A12] += c->fs[1];
    set_result_flags(c, r[A9]);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xB8}})) return true;
    r[A1] = entered_initials(c);
    if (add_to_table(c)) return true;
    entry_done(c);
    return true;
}

namespace {
template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
template <void (*F)(gsp_t *)>
int leaf(gsp_t *c)
{
    F(c);
    return returns(c);
}
} // namespace

void bind_score_tables(const Symbols &s)
{
    bind_score_rows(s);
    bind_palette_allocation(s);
    bind_sound_effects(s);
    bind_object_lists(s);
    a.bad_audit = s("BAD_AUD");
    a.dirty_words = s("__blk301#dw_table");
    a.grid_letters = s("__blk301#init_table1");
    a.font9 = s("font9_ascii");
    a.dot = s("OSGEMD_DOT");
    a.yellow = s("FNT9YEL_P");
    a.where = s("WHERE_BLOCK");
    a.objid = s("mess_objid");
    a.current[0] = s("__blk301#currentinit1_mes");
    a.current[1] = s("__blk301#currentinit2_mes");
    // TODO(6.3): cut, cabinet - the CMOS table access below stays the original's
    a.beaten = s("BEATEN_TAB");
    a.inter = s("INTER_TAB");
    a.tag = s("TAG_TAB");
    a.auto_init = s("auto_init");
    a.entered = s("entered_inits");
    a.howard = s("howard_wins");
    a.red = s("FNT9RED_P");
    a.white = s("FNT9WHT2P");
    a.red_table = s("fnt9_red_white");
    a.white_table = s("fnt9_blue_white");
    a.cycle = s("CYCLE_TABLE");
    a.after_entry = s("HSTD::SPECIAL_ENTRY.after_a1");
    a.sucide = s("SUCIDE");
    a.high_level = s("FIND_HIGH_TABLE_LEVEL");
    a.low_level = s("FIND_LOW_TABLE_LEVEL");
}

bool register_score_tables(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_score_tables(s);
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"are_inits_dirty", leaf<inits_dirty>},
        {"new_cursor_pos", entry<cursor_position>},
        {"print_init_string", entry<initials_string>},
        {"draw_letter_grid", entry<letter_grid>},
        {"CHECK_SCORE", entry<check_score>},
        {"FIND_HIGH_TABLE_LEVEL", entry<table_level<true>>},
        {"FIND_LOW_TABLE_LEVEL", entry<table_level<false>>},
        {"TEST_NUM_ICON", entry<count_icons>},
        {"COMPARE_INITIALS", entry<compare_initials>},
        {"COMPARE_INITS", [](gsp_t *c) { bool matched; return compare_inits(c, matched) && !c->stop ? returns(c) : 1; }},
        {"SORT_BEATEN_TABLE", entry<sort_beaten>},
        {"SPECIAL_ADD_ENTRY", entry<special_add_entry>},
        {"TAG_ENTRY", entry<add_entry<true>>},
        {"ADD_ENTRY", entry<add_entry<false>>},
        {"VERIFY_LETTER", leaf<verify_letter>},
        {"do_that_cycle", entry<cycle_colours>},
        {"do_entry", entry_score},
        {"do_entry_time", entry_time},
        {"SPECIAL_ENTRY", special_entry},
    };
    if (!error.empty()) return false;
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

// STRING.ASM: the message buffers (decimal numbers, copies, joins), string widths and printing a byte string as one
// screen-relative sprite per available glyph, left / centre / right justified.
#include "game/decimal.h"
#include "game/text_render.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t buffer, buffer2, font, palette, origin_x, x, y, space, spacing, line_height, object_id, justify,
        ignore_width, z, left, left_z, center, right, no_justify, print_centered;
} text;
native::Probe glyph("print_string: a character object"), space("print_string: a space"),
    newline("print_string: a new line"), missing("print_string: a character with no image"),
    other_justify("print_string: a new line justified by another routine"), capped("dec_to_asc: capped at the maximum"),
    leading_zero("dec_to_asc: a leading zero left out"), length_space("get_string_len2: a space"),
    length_glyph("get_string_len2: a character"), length_missing("get_string_len2: a character with no image"),
    length_ignored("get_string_len2: character widths ignored"), centered("#center_justify"),
    right_justified("#right_justify"), with_z("print_string_with_zb: a character at mess_z"),
    message_printed("print_message"), message_set("setup_message");

// Byte loads sign-extend (MOVB *Rs,Rd); MOVE to memory leaves the flags.
uint32_t load_byte(gsp_t *c, uint32_t at)
{
    const auto value = gsp_sext(read_raw(c, at, 8), 8);
    set_result_flags(c, value);
    return value;
}
uint32_t load_word(gsp_t *c, uint32_t at)
{
    const auto value = rd_word(c, at);
    set_result_flags(c, value);
    return value;
}
uint32_t load_field1(gsp_t *c, uint32_t at)
{
    const auto value = load_field(c, at, 1);
    set_result_flags(c, value);
    return value;
}

void align_left(gsp_t *c)
{
    c->r[A0] = load_word(c, text.origin_x);
    wr_word(c, text.x, c->r[A0]);
}

// get_string_len2: a2 the width in pixels of the string at a4 up to its end or a new line (a4 left there).
void string_length(gsp_t *c)
{
    auto &r = c->r;
    r[A2] = 0;
    c->z = 1;
    r[A4] = gsp_sub(c, r[A4], 8, 0);
    for (;;) {
        r[A4] = gsp_add(c, r[A4], 8, 0);
        r[A0] = load_byte(c, r[A4]) & 0xFF;
        c->z = r[A0] == 0;
        if (r[A0] == 0) break;
        gsp_sub(c, r[A0], 1, 0);
        if (r[A0] == 1) break;
        gsp_sub(c, r[A0], 32, 0);
        if (r[A0] == 32) {
            native::hit(length_space);
            r[A0] = load_word(c, text.space);
            r[A2] = gsp_add(c, r[A2], r[A0], 0);
            continue;
        }
        r[A0] = gsp_sll(c, r[A0], 5);
        r[A1] = load_field1(c, text.font);
        r[A0] = gsp_add(c, r[A0], r[A1], 0);
        r[A1] = load_field1(c, r[A0]);
        if (r[A1] == 0) {
            native::hit(length_missing);
            continue;
        }
        native::hit(length_glyph);
        r[A0] = load_word(c, text.ignore_width);
        if (r[A0] == 0) {
            r[A0] = load_word(c, r[A1]);
            r[A2] = gsp_add(c, r[A2], r[A0], 0);
        } else
            native::hit(length_ignored);
        r[A0] = load_word(c, text.spacing);
        r[A2] = gsp_add(c, r[A2], r[A0], 0);
    }
    r[A0] = load_word(c, text.spacing);
    r[A2] = gsp_sub(c, r[A2], r[A0], 0);
}

// #center_justify / #right_justify: the line at a4 starts half / all its width left of mess_cursx (PUSH a2,a4).
template <bool Center>
void justify(gsp_t *c)
{
    auto &r = c->r;
    native::hit(Center ? centered : right_justified);
    save_register(c, r[A2]);
    save_register(c, r[A4]);
    {
        const Frame f(c);
        string_length(c);
    }
    if (Center) r[A2] = gsp_srl(c, r[A2], 1);
    r[A0] = load_word(c, text.origin_x);
    r[A0] = gsp_sub(c, r[A0], r[A2], 0);
    wr_word(c, text.x, r[A0]);
    r[A4] = restore_register(c);
    r[A2] = restore_register(c);
}

// CALL @mess_justify (a0 the routine) for a new line.
bool justify_line(gsp_t *c)
{
    const Frame f(c);
    const auto routine = c->r[A0];
    if (routine == text.left || routine == text.left_z) align_left(c);
    else if (routine == text.center) justify<true>(c);
    else if (routine == text.right) justify<false>(c);
    else if (routine != text.no_justify) {
        native::hit(other_justify);
        return call(c, routine, {}, 0);
    }
    return true;
}

// The character object (BEGINOBJP, PUSH a4,a8 around it); the cursor moves on by its width and the spacing.
bool draw_glyph(gsp_t *c, bool at_mess_z)
{
    auto &r = c->r;
    native::hit(glyph);
    if (at_mess_z) native::hit(with_z);
    const auto string = r[A4], saved_object = r[A8];
    if (!call_cpp<begin_palette_object>(c, {{B0, load_field(c, text.palette, 1)}, {A0, rd_word(c, text.x) << 16},
            {A1, rd_word(c, text.y) << 16}, {A3, at_mess_z ? load_field(c, text.z, 1) : 20000},
            {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL}, {A5, rd_word(c, text.object_id)}, {A6, 0}, {A7, 0}},
            3)) return false;
    r[A1] = load_word(c, text.x);
    r[A0] = load_word(c, text.ignore_width);
    if (r[A0] == 0) {
        r[A0] = rd_word(c, r[A8] + eq::display::OSIZEX);
        r[A1] = gsp_add(c, r[A1], r[A0], 0);
    }
    r[A0] = load_word(c, text.spacing);
    r[A1] = gsp_add(c, r[A1], r[A0], 0);
    wr_word(c, text.x, r[A1]);
    r[A8] = saved_object;
    r[A4] = string;
    set_result_flags(c, string);
    return true;
}

// print_string2b / print_string_with_zb: the string at a4 from the cursor, z 20000 or mess_z.
bool print_line(gsp_t *c, bool at_mess_z)
{
    auto &r = c->r;
    r[A4] = gsp_sub(c, r[A4], 8, 0);
    for (;;) {
        r[A4] = gsp_add(c, r[A4], 8, 0);
        r[A0] = load_byte(c, r[A4]) & 0xFF;
        if (!r[A0]) {
            c->z = 1;
            return true;
        }
        if (r[A0] == 1) {
            native::hit(newline);
            r[A0] = load_word(c, text.line_height);
            r[A1] = load_word(c, text.y);
            r[A1] = gsp_add(c, r[A1], r[A0], 0);
            wr_word(c, text.y, r[A1]);
            r[A0] = load_field1(c, text.justify);
            r[A4] = gsp_add(c, r[A4], 8, 0);
            if (!justify_line(c)) return false;
            r[A4] = gsp_sub(c, r[A4], 8, 0);
            continue;
        }
        if (r[A0] == 32) {
            native::hit(space);
            r[A0] = load_word(c, text.space);
            r[A1] = load_word(c, text.x);
            r[A1] = gsp_add(c, r[A1], r[A0], 0);
            wr_word(c, text.x, r[A1]);
            continue;
        }
        r[A0] = gsp_sll(c, r[A0], 5);
        r[A1] = load_field1(c, text.font);
        r[A0] = gsp_add(c, r[A0], r[A1], 0);
        r[A2] = load_field1(c, r[A0]);
        if (!r[A2]) {
            native::hit(missing);
            continue;
        }
        if (!draw_glyph(c, at_mess_z)) return false;
    }
}

// A justified print: mess_justify the routine, the first line justified (CALLR), printed (CALLR).
template <bool Center, bool AtMessZ>
bool print_justified(gsp_t *c)
{
    c->r[A0] = Center ? text.center : text.right;
    set_result_flags(c, c->r[A0]);
    store_field(c, text.justify, 1, c->r[A0]);
    {
        const Frame f(c);
        justify<Center>(c);
    }
    const Frame f(c);
    return print_line(c, AtMessZ);
}

template <bool Center, bool AtMessZ>
bool print_buffer_justified(gsp_t *c)
{
    c->r[A4] = text.buffer;
    return print_justified<Center, AtMessZ>(c);
}

// print_string_with_z: message_buffer from mess_cursx, left justified, at mess_z.
} // namespace

bool print_buffer_with_z(gsp_t *c)
{
    auto &r = c->r;
    r[A4] = text.buffer;
    r[A0] = text.left_z;
    store_field(c, text.justify, 1, r[A0]);
    align_left(c);
    return print_line(c, true);
}

// The last digits of dec_to_asc: the packed decimal (a0 its first digit's source, a1 the rest) as ASCII at a2, no
// leading zeros, the last digit always; NUL terminated.
void decimal_digits(gsp_t *c)
{
    auto &r = c->r;
    r[A3] = 0;
    c->z = 1;
    for (unsigned shift = 24; shift; shift -= 4) {
        if (shift != 24) {
            r[A0] = r[A1];
            set_result_flags(c, r[A0]);
        }
        r[A0] &= 0xFu << shift;
        c->z = r[A0] == 0;
        r[A0] = gsp_srl(c, r[A0], shift);
        if (r[A0] == 0) {
            set_result_flags(c, r[A3]);
            if (r[A3] == 0) {
                native::hit(leading_zero);
                continue;
            }
        }
        r[A3] = gsp_add(c, r[A3], 1, 0);
        r[A0] = gsp_add(c, r[A0], '0', 0);
        write_raw(c, r[A2], 8, r[A0]);
        r[A2] = gsp_add(c, r[A2], 8, 0);
    }
    r[A0] = r[A1];
    r[A0] = gsp_add(c, r[A0] & 0xF, '0', 0);
    write_raw(c, r[A2], 8, r[A0]);
    r[A2] = gsp_add(c, r[A2], 8, 0);
    r[A0] = 0;
    c->z = 1;
    write_raw(c, r[A2], 8, 0);
}

// dec_to_asc: a0 (at most a1) as decimal ASCII in message_buffer2.
namespace {
bool decimal_to_ascii(gsp_t *c)
{
    auto &r = c->r;
    gsp_sub(c, r[A1], r[A0], 0);
    if (r[A1] <= r[A0]) {
        native::hit(capped);
        r[A0] = r[A1];
        set_result_flags(c, r[A0]);
    }
    c->c = 0;
    set_result_flags(c, r[A0] = pack_decimal(r[A0]));
    r[A1] = r[A0];
    r[A2] = text.buffer2;
    set_result_flags(c, r[A2]);
    decimal_digits(c);
    return true;
}

// The byte copy loop of the copies and joins: from after `from` to after `to`, the NUL included.
void copy_bytes(gsp_t *c, int to, int from)
{
    auto &r = c->r;
    do {
        r[to] = gsp_add(c, r[to], 8, 0);
        r[from] = gsp_add(c, r[from], 8, 0);
        write_raw(c, r[to], 8, read_raw(c, r[from], 8));
        r[A0] = load_byte(c, r[from]);
    } while (r[A0] != 0);
}

// The NUL of message_buffer: `at` on the byte before it.
void find_end(gsp_t *c, int at)
{
    auto &r = c->r;
    r[at] = text.buffer - 8;
    do {
        r[at] = gsp_add(c, r[at], 8, 0);
        r[A0] = load_byte(c, r[at]);
    } while (r[A0] != 0);
    r[at] = gsp_sub(c, r[at], 8, 0);
}

// copy_string / concat_string: message_buffer2 into message_buffer, or after its string.
template <bool Join>
bool copy_buffer2(gsp_t *c)
{
    auto &r = c->r;
    if (Join) find_end(c, A2);
    else r[A2] = text.buffer - 8;
    r[A3] = text.buffer2 - 8;
    set_result_flags(c, r[A3]);
    copy_bytes(c, A2, A3);
    return true;
}

// copy_rom_string / concat_rom_string: the string at a4 into message_buffer, or after its string.
template <bool Join>
bool copy_rom(gsp_t *c)
{
    auto &r = c->r;
    if (Join) find_end(c, A1);
    else {
        r[A1] = text.buffer - 8;
        set_result_flags(c, r[A1]);
    }
    r[A4] = gsp_sub(c, r[A4], 8, 0);
    copy_bytes(c, A1, A4);
    return true;
}

// The message header at a2 (font, space width, spacing, cursor x / y, palette) into the print variables; objects
// TYPTEXT. a2 left after it.
void read_message_header(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = eq::game::TYPTEXT;
    wr_word(c, text.object_id, r[A0]);
    const auto field1 = [&](uint32_t to) {
        r[A0] = load_field1(c, r[A2]);
        r[A2] += c->fs[1];
        store_field(c, to, 1, r[A0]);
    };
    const auto word = [&](uint32_t to) {
        r[A0] = load_word(c, r[A2]);
        r[A2] += 16;
        wr_word(c, to, r[A0]);
    };
    field1(text.font);
    word(text.space);
    word(text.spacing);
    word(text.origin_x);
    word(text.y);
    field1(text.palette);
}

} // namespace

bool print_centered_buffer_with_z(gsp_t *c) { return print_buffer_justified<true, true>(c); }
bool format_decimal_text(gsp_t *c) { return decimal_to_ascii(c); }
bool copy_formatted_text(gsp_t *c) { return copy_buffer2<false>(c); }
bool append_formatted_text(gsp_t *c) { return copy_buffer2<true>(c); }
bool copy_rom_text(gsp_t *c) { return copy_rom<false>(c); }
bool append_rom_text(gsp_t *c) { return copy_rom<true>(c); }

bool print_centered_text(gsp_t *c) { return print_justified<true, false>(c); }

// setup_message: the header at a2; no justification.
bool setup_message(gsp_t *c)
{
    native::hit(message_set);
    read_message_header(c);
    c->r[A0] = text.no_justify;
    set_result_flags(c, c->r[A0]);
    store_field(c, text.justify, 1, c->r[A0]);
    return true;
}

// The print routine in a JAM_STR header receives the inline string in A4.
bool print_message(gsp_t *c)
{
    auto &r = c->r;
    native::hit(message_printed);
    for (int reg = A4; reg <= A11; ++reg) {
        set_stack_pointer(c, stack_pointer(c) - 32);
        wr_long(c, stack_pointer(c), r[reg]);
    }
    read_message_header(c);
    r[A0] = load_field1(c, r[A2]);
    r[A2] += c->fs[1];
    r[A4] = r[A2];
    set_result_flags(c, r[A4]);
    if (r[A0] == text.print_centered) {
        if (!call_cpp<print_centered_text>(c)) return false;
    } else if (!call(c, r[A0])) return false;
    for (int reg = A11; reg >= A4; --reg) {
        r[reg] = rd_long(c, stack_pointer(c));
        set_stack_pointer(c, stack_pointer(c) + 32);
    }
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

bool print_left_text(gsp_t *c, uint32_t string)
{
    c->r[A4] = string;
    c->r[A0] = text.left;
    store_field(c, text.justify, 1, c->r[A0]);
    align_left(c);
    return print_line(c, false);
}

bool print_left_buffer(gsp_t *c) { return print_left_text(c, text.buffer); }
bool print_left_operand(gsp_t *c) { return print_left_text(c, c->r[A4]); }
bool print_centered_buffer(gsp_t *c) { return print_buffer_justified<true, false>(c); }
bool print_right_buffer(gsp_t *c) { return print_buffer_justified<false, false>(c); }

void bind_text_render(const Symbols &s)
{
    bind_object_lists(s);
    text = {s("message_buffer"), s("message_buffer2"), s("message_ascii"), s("message_palette"), s("mess_cursx"),
            s("mess_cursx2"), s("mess_cursy"), s("mess_space_width"), s("mess_spacing"), s("mess_line_spacing"),
            s("mess_objid"), s("mess_justify"), s("IGNORE_CHAR_WIDTH"), s("mess_z"), s("__blk28#left_justify"),
            s("__blk32#left_justify"), s("__blk19#center_justify"), s("__blk24#right_justify"), s("__blk37#rets"),
            s("print_string_C2")};
}

bool register_text_render(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_text_render(s);
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"__blk28#left_justify", leaf<align_left>},
        {"__blk32#left_justify", leaf<align_left>},
        {"__blk19#center_justify", leaf<justify<true>>},
        {"__blk24#right_justify", leaf<justify<false>>},
        {"__blk37#rets", [](gsp_t *c) { return returns(c); }},
        {"print_string", entry<print_left_buffer>},
        {"print_string2", entry<print_left_operand>},
        {"print_string2b", [](gsp_t *c) { return print_line(c, false) ? returns(c) : 1; }},
        {"print_string_with_zb", [](gsp_t *c) { return print_line(c, true) ? returns(c) : 1; }},
        {"print_string_with_z", entry<print_buffer_with_z>},
        {"print_string_C", entry<print_centered_buffer>},
        {"print_string_C2", entry<print_justified<true, false>>},
        {"print_string_Z2", entry<print_buffer_justified<true, true>>},
        {"print_string_R", entry<print_right_buffer>},
        {"print_string_R2", entry<print_justified<false, false>>},
        {"get_string_len2", leaf<string_length>},
        {"dec_to_asc", entry<decimal_to_ascii>},
        {"dec_to_asc_new_entry", leaf<decimal_digits>},
        {"copy_string", entry<copy_buffer2<false>>},
        {"concat_string", entry<copy_buffer2<true>>},
        {"copy_rom_string", entry<copy_rom<false>>},
        {"concat_rom_string", entry<copy_rom<true>>},
        {"setup_message", entry<setup_message>},
        {"print_message", entry<print_message>},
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

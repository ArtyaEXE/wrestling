// STRING.ASM: render a byte string as one screen-relative sprite per available glyph.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t buffer, font, palette, origin_x, x, y, space, spacing, line_height, object_id;
    uint32_t justify, ignore_width, left, create;
} text;
constexpr uint32_t kAfterJustify = 0xff8f0f30u, kAfterObject = 0xff8f1250u;
native::Probe glyph("print_string: a character object"), space("print_string: a space"),
              newline("print_string: a new line"), missing("print_string: a character with no image");

int align_left(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, text.origin_x, 0);
    wr_word(c, text.x, c->r[A0]);
    return returns(c);
}

int next_line(gsp_t *c)
{
    native::hit(newline);
    c->r[A0] = rd_word(c, text.line_height);
    c->r[A1] = rd_word(c, text.y) + c->r[A0];
    wr_word(c, text.y, c->r[A1]);
    c->r[A0] = rd_long(c, text.justify);
    c->r[A4] = gsp_add(c, c->r[A4], 8, 0);
    return native::call_original(c, c->r[A0], kAfterJustify);
}

void advance_space(gsp_t *c)
{
    native::hit(space);
    c->r[A0] = rd_word(c, text.space);
    c->r[A1] = rd_word(c, text.x) + c->r[A0];
    wr_word(c, text.x, c->r[A1]);
}

bool find_glyph(gsp_t *c)
{
    c->r[A1] = rd_long(c, text.font);
    c->r[A0] = c->r[A1] + (c->r[A0] << 5);
    c->r[A2] = rd_long(c, c->r[A0]);
    if (c->r[A2]) return true;
    native::hit(missing);
    return false;
}

int create_glyph(gsp_t *c)
{
    native::hit(glyph);
    auto &r = c->r;
    native::push_l(c, r[A4]);
    native::push_l(c, r[A8]);
    r[B0] = rd_long(c, text.palette);
    r[A0] = rd_word(c, text.x) << 16;
    r[A1] = gsp_sll(c, rd_word(c, text.y), 16);
    r[A3] = 20000;
    r[A4] = eq::sys::DMAWNZ | eq::display::M_SCRNREL;
    r[A5] = native::mov_ld(c, text.object_id, 0);
    r[A6] = r[A7] = 0;
    c->z = 1;
    return native::call_original(c, text.create, kAfterObject);
}

int scan_text(gsp_t *c)
{
    for (;;) {
        c->r[A4] = gsp_add(c, c->r[A4], 8, 0);
        c->r[A0] = native::mov(c, gsp_rd(c, c->r[A4], 8));
        switch (c->r[A0]) {
        case 0: return returns(c);
        case 1: return next_line(c);
        case 32: advance_space(c); break;
        default: if (find_glyph(c)) return create_glyph(c);
        }
    }
}

int start_line(gsp_t *c)
{
    c->r[A4] -= 8;
    return scan_text(c);
}

int print_left(gsp_t *c)
{
    wr_long(c, text.justify, text.left);
    c->r[A0] = rd_word(c, text.origin_x);
    wr_word(c, text.x, c->r[A0]);
    return start_line(c);
}

int advance_glyph(gsp_t *c)
{
    c->r[A0] = rd_word(c, text.spacing);
    c->r[A1] += c->r[A0];
    wr_word(c, text.x, c->r[A1]);
    c->r[A8] = native::pop_l(c);
    c->r[A4] = native::pop_l(c);
    return scan_text(c);
}

int include_width(gsp_t *c)
{
    c->r[A1] += rd_word(c, c->r[A8] + eq::display::OSIZEX);
    return advance_glyph(c);
}

int glyph_ready(gsp_t *c)
{
    c->r[A1] = rd_word(c, text.x);
    return rd_word(c, text.ignore_width) ? advance_glyph(c) : include_width(c);
}

int read_glyph(gsp_t *c) { return find_glyph(c) ? create_glyph(c) : scan_text(c); }
int skip_space(gsp_t *c) { advance_space(c); return scan_text(c); }
int check_space(gsp_t *c) { return c->r[A0] == 32 ? skip_space(c) : read_glyph(c); }
} // namespace

bool register_text_render(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    text = {s("message_buffer"), s("message_ascii"), s("message_palette"), s("mess_cursx"), s("mess_cursx2"),
            s("mess_cursy"), s("mess_space_width"), s("mess_spacing"), s("mess_line_spacing"), s("mess_objid"),
            s("mess_justify"), s("IGNORE_CHAR_WIDTH"), s("__blk28#left_justify"), s("BEGINOBJP")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {text.left, align_left, "left_justify"},
        {s("print_string"), [](gsp_t *c){ c->r[A4] = text.buffer; return print_left(c); }, "print_string"},
        {s("print_string2"), print_left, "print_string2"}, {s("print_string2b"), start_line, "print_string2b"},
        {s("__blk28#next_char"), scan_text, "print_string: next character"},
        {0xff8f0e00u, [](gsp_t *c){ return c->r[A0] == 1 ? next_line(c) : check_space(c); }, "print_string: classify"},
        {0xff8f0e30u, next_line, "print_string: newline"}, {kAfterJustify, start_line, "print_string: aligned"},
        {s("__blk28#no_newline"), check_space, "print_string: check space"}, {0xff8f0f90u, skip_space, "print_string: space"},
        {s("__blk28#no_space"), read_glyph, "print_string: look up image"}, {0xff8f10b0u, create_glyph, "print_string: create"},
        {kAfterObject, glyph_ready, "print_string: glyph ready"}, {0xff8f12c0u, include_width, "print_string: width"},
        {s("__blk28#IGNORE_IT"), advance_glyph, "print_string: spacing"}, {s("__blk28#done"), returns, "print_string: done"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

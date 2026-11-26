// STRING.ASM: render a byte string as one screen-relative sprite per available glyph.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t buffer, font, palette, origin_x, x, y, space, spacing, line_height, object_id, justify, ignore_width, left, create;
} text;
native::Probe glyph("print_string: a character object"), space("print_string: a space"),
              newline("print_string: a new line"), missing("print_string: a character with no image");

void align_left(gsp_t *c)
{
    c->r[A0] = rd_word(c, text.origin_x);
    wr_word(c, text.x, c->r[A0]);
}

bool draw_glyph(gsp_t *c, uint32_t image)
{
    native::hit(glyph);
    const auto string = c->r[A4], saved_object = c->r[A8];
    // BEGINOBJP takes the palette in B0. The original saves A4 and A8 around its call.
    if (!call(c, text.create, {{B0, rd_long(c, text.palette)}, {A0, rd_word(c, text.x) << 16},
            {A1, rd_word(c, text.y) << 16}, {A2, image}, {A3, 20000},
            {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL}, {A5, rd_word(c, text.object_id)},
            {A6, 0}, {A7, 0}}, 3)) return false; // TODO(objects): call the ordinary C++ entry.
    const auto width = rd_word(c, text.ignore_width) ? 0 : rd_word(c, c->r[A8] + eq::display::OSIZEX);
    c->r[A1] = rd_word(c, text.x) + width + rd_word(c, text.spacing);
    wr_word(c, text.x, c->r[A1]);
    c->r[A8] = saved_object;
    c->r[A4] = string;
    return true;
}

bool print_line(gsp_t *c)
{
    for (;;) {
        const auto ch = gsp_rd(c, c->r[A4], 8);
        if (!ch) {
            c->r[A0] = 0;
            c->z = 1; c->n = c->v = 0; c->c = c->r[A4] < 8;
            return true;
        }
        if (ch == 1) {
            native::hit(newline);
            c->r[A1] = rd_word(c, text.y) + rd_word(c, text.line_height);
            wr_word(c, text.y, c->r[A1]);
            c->r[A4] += 8;
            const auto justify = rd_long(c, text.justify);
            if (justify == text.left) align_left(c);
            else if (!call(c, justify, {{A0, justify}})) return false;
            continue;
        }
        if (ch == 32) {
            native::hit(space);
            c->r[A1] = rd_word(c, text.x) + rd_word(c, text.space);
            wr_word(c, text.x, c->r[A1]);
        } else {
            const auto image = rd_long(c, rd_long(c, text.font) + ch * 32);
            if (image) {
                if (!draw_glyph(c, image)) return false;
            } else native::hit(missing);
        }
        c->r[A4] += 8;
    }
}
} // namespace

bool print_left_text(gsp_t *c, uint32_t string)
{
    c->r[A4] = string;
    wr_long(c, text.justify, text.left);
    align_left(c);
    return print_line(c);
}

bool register_text_render(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    text = {s("message_buffer"), s("message_ascii"), s("message_palette"), s("mess_cursx"), s("mess_cursx2"),
            s("mess_cursy"), s("mess_space_width"), s("mess_spacing"), s("mess_line_spacing"), s("mess_objid"),
            s("mess_justify"), s("IGNORE_CHAR_WIDTH"), s("__blk28#left_justify"), s("BEGINOBJP")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {text.left, [](gsp_t *c){ align_left(c); c->z = !c->r[A0]; c->n = c->r[A0] >> 31; c->v = 0; return returns(c); }},
        {s("print_string"), [](gsp_t *c){ return print_left_text(c, text.buffer) ? returns(c) : 1; }},
        {s("print_string2"), [](gsp_t *c){ return print_left_text(c, c->r[A4]) ? returns(c) : 1; }},
        {s("print_string2b"), [](gsp_t *c){ return print_line(c) ? returns(c) : 1; }}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "print string")) {
            error = "cannot register text renderer";
            return false;
        }
    return true;
}
} // namespace wwf::game

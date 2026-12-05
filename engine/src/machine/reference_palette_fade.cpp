// PAL.ASM fade processes share their brightness range, step, exclusions and staging buffers.
#include "machine/reference_palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t start, end, increment, exclude, sky, initial_sky, buffers, palettes, sleep, wake, die;
} fade;
native::Probe tick("do_fade: a tick"), transformed("do_fade: a palette"), excluded("do_fade: a palette left alone");

void scale_color(gsp_t *c, uint32_t color)
{
    const auto level = gsp_zext(c->r[A10], c->fs[1]);
    // Red uses the entire upper portion of the field read by PAL.ASM.
    const auto blue = ((color & 31u) * level) >> 8;
    const auto green = (((color >> 5) & 31u) * level) >> 8;
    const auto red = ((color >> 10) * level) >> 8;
    c->r[A9] = green << 5;
    c->r[A11] = red << 10;
    c->r[A7] = blue | c->r[A9] | c->r[A11];
}

bool skip_palette(gsp_t *c)
{
    auto &r = c->r;
    r[A7] = gsp_ld(c, fade.exclude, 1);
    if (!r[A7]) return false;
    for (;;) {
        r[A9] = gsp_ld(c, r[A7], 1);
        r[A7] += c->fs[1];
        if (!r[A9]) return false;
        if (r[A9] == r[A2]) {
            native::hit(excluded);
            return true;
        }
    }
}

void fade_palette(gsp_t *c)
{
    auto &r = c->r;
    native::hit(transformed);
    r[A5] = gsp_ld(c, r[A2], 0);
    r[A2] += c->fs[0];
    r[A8] = r[A5];
    r[A6] = r[A4];
    do {
        scale_color(c, gsp_ld(c, r[A2], 0));
        r[A2] += c->fs[0];
        gsp_st(c, r[A6], 0, r[A7]);
        r[A6] += c->fs[0];
    } while (--r[A8]);
    const auto next_slot = r[A1], next_color = r[A2];
    r[A0] = r[A4];
    r[A1] = (eq::sys::NUMPAL - r[A3]) << 8;
    r[A2] = r[A5];
    { Frame call(c); queue_palette(c); }
    r[A1] = next_slot;
    r[A2] = next_color;
}

int draw_fade(gsp_t *c)
{
    auto &r = c->r;
    native::hit(tick);
    scale_color(c, rd_word(c, fade.initial_sky));
    gsp_st(c, fade.sky, 0, r[A7]);
    r[A1] = fade.palettes;
    r[A4] = fade.buffers;
    for (r[A3] = eq::sys::NUMPAL; r[A3]; --r[A3]) {
        r[A2] = gsp_ld(c, r[A1], 1);
        r[A1] += c->fs[1];
        if (r[A2] && !skip_palette(c)) fade_palette(c);
        r[A4] = gsp_add(c, r[A4], eq::pal_asm::FPALSZ, 0);
    }
    return sleep(c, fade.sleep, 1, fade.wake);
}

int begin_fade(gsp_t *c)
{
    c->r[A0] = rd_word(c, fade.sky);
    gsp_st(c, fade.initial_sky, 0, c->r[A0]);
    c->r[A10] = rd_word(c, fade.start);
    return draw_fade(c);
}

template<unsigned Start, unsigned End> int set_fade_range(gsp_t *c)
{
    gsp_st(c, fade.exclude, 1, c->r[A10]);
    gsp_st(c, fade.start, 0, Start);
    gsp_st(c, fade.end, 0, End);
    gsp_st(c, fade.increment, 0, Start == 128 || End == 128 ? 16u : c->r[A11]);
    return begin_fade(c);
}

int advance_fade(gsp_t *c)
{
    auto &r = c->r;
    const auto start = rd_word(c, fade.start);
    r[A1] = rd_word(c, fade.end);
    r[A0] = rd_word(c, fade.increment);
    if (r[A1] > start) {
        r[A10] += r[A0];
        gsp_sub(c, r[A10], r[A1], 0);
        if (c->c || c->z) return draw_fade(c);
    } else {
        r[A10] -= r[A0];
        gsp_sub(c, r[A10], r[A1], 0);
        if (c->n == c->v) return draw_fade(c);
    }
    return die(c, fade.die);
}
}

bool register_palette_fades(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_queue(s);
    fade = {s("fade_start"), s("fade_end"), s("fade_inc"), s("fade_list"), s("IRQSKYE"), s("irqskyeo"),
            s("FADERAM"), s("PALRAM"), s("PRCSLP"), s("PAL::__blk76.empty_pal.wake"), s("SUCIDE")};
    struct Entry { uint32_t address; gsp_native_fn body; const char *name; };
    const Entry entries[] = {{s("fade_up"), set_fade_range<0,256>, "fade_up"},
                             {s("fade_down"), set_fade_range<256,0>, "fade_down"},
                             {s("fade_up_half"), set_fade_range<128,256>, "fade_up_half"},
                             {s("fade_down_half"), set_fade_range<256,128>, "fade_down_half"},
                             {s("do_fade"), begin_fade, "do_fade"}, {fade.wake, advance_fade, "do_fade: wake"}};
    if (!error.empty()) return false;
    for (const auto &entry : entries)
        if (!register_native_entry(entry.address, entry.body, entry.name)) {
            error = "cannot register palette fades";
            return false;
        }
    return true;
}
}

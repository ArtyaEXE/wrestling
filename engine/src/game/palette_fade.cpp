// PAL.ASM fades share the current range, exclusions and staging buffers.
#include "game/palette_tasks.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t start, end, step, exclude, sky, initial_sky, buffers, palettes;
} fade;
native::Probe tick("do_fade: a tick"), transformed("do_fade: a palette"), excluded("do_fade: a palette left alone");

uint32_t signed_word(gsp_t *c, uint32_t address)
{
    return static_cast<int16_t>(read_raw(c, address, 16));
}

uint32_t dim(uint32_t color, uint32_t level, ProcessLocals &locals)
{
    const auto blue = ((color & 31u) * level) >> 8;
    const auto green = (((color >> 5) & 31u) * level) >> 8;
    // The arcade calculation shifts the sign-extended source before scaling red.
    const auto red = ((color >> 10) * level) >> 8;
    locals.a9 = green << 5;
    locals.a11 = red << 10;
    return blue | locals.a9 | locals.a11;
}

bool skip_palette(gsp_t *c, uint32_t palette, ProcessLocals &locals)
{
    auto list = rd_long(c, fade.exclude);
    if (!list) return false;
    while ((locals.a9 = rd_long(c, list)) != 0) {
        if (locals.a9 == palette) {
            native::hit(excluded);
            return true;
        }
        list += 32;
    }
    return false;
}

ProcessLocals draw_fade(gsp_t *c, ProcessLocals locals)
{
    namespace P = eq::sys;
    native::hit(tick);
    wr_word(c, fade.sky, dim(signed_word(c, fade.initial_sky), locals.a10, locals));
    for (unsigned bank = 0; bank < P::NUMPAL; ++bank) {
        const auto palette = rd_long(c, fade.palettes + bank * P::PALRSIZ);
        if (!palette || skip_palette(c, palette, locals)) continue;
        native::hit(transformed);
        const auto count = read_raw(c, palette, 16);
        const auto buffer = fade.buffers + bank * eq::pal_asm::FPALSZ;
        for (unsigned i = 0; i < count; ++i) {
            const auto offset = i * 16;
            wr_word(c, buffer + offset, dim(signed_word(c, palette + 16 + offset), locals.a10, locals));
        }
        locals.a8 = 0;
        queue_palette_transfer(c, buffer, bank << 8, count);
    }
    return locals;
}
} // namespace

void bind_fade_data(const Symbols &s)
{
    fade = {s("fade_start"), s("fade_end"), s("fade_inc"), s("fade_list"), s("IRQSKYE"), s("irqskyeo"),
            s("FADERAM"), s("PALRAM")};
}

ProcessLocals begin_palette_fade(gsp_t *c, PaletteFade range, ProcessLocals locals)
{
    if (range != PaletteFade::configured) {
        const bool up = range == PaletteFade::up || range == PaletteFade::up_half;
        const bool half = range == PaletteFade::up_half || range == PaletteFade::down_half;
        wr_long(c, fade.exclude, locals.a10);
        wr_word(c, fade.start, up ? (half ? 128 : 0) : 256);
        wr_word(c, fade.end, up ? 256 : (half ? 128 : 0));
        wr_word(c, fade.step, half ? 16 : locals.a11);
    }
    wr_word(c, fade.initial_sky, read_raw(c, fade.sky, 16));
    locals.a10 = signed_word(c, fade.start);
    return draw_fade(c, locals);
}

std::optional<ProcessLocals> advance_palette_fade(gsp_t *c, ProcessLocals locals)
{
    const auto start = signed_word(c, fade.start);
    const auto end = signed_word(c, fade.end);
    const auto step = signed_word(c, fade.step);
    if (end > start) {
        locals.a10 += step;
        if (locals.a10 > end) return std::nullopt;
    } else {
        locals.a10 -= step;
        if (static_cast<int32_t>(locals.a10) < static_cast<int32_t>(end)) return std::nullopt;
    }
    return draw_fade(c, locals);
}
}

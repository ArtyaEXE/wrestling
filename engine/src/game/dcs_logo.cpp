// ATTRACT.ASM: draw the DCS logo's rotating and falling groups into the current display page.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t palette, page, pixels; } logo;
native::Probe paletteSetup("DCS logo: SET_UP_PAL"), spinning("DCS logo: a flying pixel group"),
              falling("DCS logo: a falling pixel group"), settled("DCS logo: a group at rest (no plot)"),
              bounced("DCS logo: a group bounces");

void set_dma_palette(gsp_t *c)
{
    native::hit(paletteSetup);
    // SET_UP_PAL waits for the hardware's longword read of DMACTRL to lose its sign bit.
    while (rd_long(c, eq::sys::DMACTRL) & 0x80000000u) {}
    auto address = eq::sys::DMAREGS;
    const auto palette = rd_word(c, logo.palette);
    for (auto word : {0x01000100u, palette, 0x00040004u, 0u, 0x20000000u, 0xe0020000u}) {
        address -= 32;
        wr_long(c, address, word);
    }
}

uint32_t page_address(gsp_t *c)
{
    return (rd_word(c, logo.page) << 3) | (rd_word(c, logo.page + 16) << 12);
}

int spin_logo(gsp_t *c)
{
    set_dma_palette(c);
    auto scanline = page_address(c) + 0x4c000u;
    auto group = logo.pixels;
    for (unsigned row = 0; row < 44; ++row, scanline += 0x2000) {
        for (unsigned col = 0; col < 31; ++col, group += 160) {
            native::hit(spinning);
            const auto velocity = rd_long(c, group + 96) + rd_long(c, group + 64);
            const auto x = rd_long(c, group + 128) + velocity;
            wr_long(c, group + 96, velocity);
            wr_long(c, group + 128, x);
            const auto screen = scanline + ((static_cast<int32_t>(x) >> 13) & 0xffff8u);
            wr_long(c, screen, rd_long(c, group));
            wr_long(c, screen + 0x1000, rd_long(c, group + 32));
        }
    }
    return returns(c);
}

int fall_logo(gsp_t *c)
{
    set_dma_palette(c);
    const auto page = page_address(c);
    const auto interrupt_enable = c->st_rest & GSP_ST_IE;
    c->st_rest &= ~GSP_ST_IE;
    const uint32_t gravity = 0x1f0;
    auto group = logo.pixels;
    for (unsigned i = 0; i < 966; ++i, group += 224) {
        const auto velocity = rd_long(c, group + 128) + gravity;
        if (!velocity) {
            native::hit(settled);
            continue;
        }
        const auto y = rd_long(c, group + 192) + velocity;
        wr_long(c, group + 192, y);
        if (static_cast<int32_t>(y) >= 0xfa000) {
            native::hit(bounced);
            wr_long(c, group + 128, 0u - gravity);
            continue;
        }
        native::hit(falling);
        const auto x = rd_long(c, group + 160) + rd_long(c, group + 96);
        wr_long(c, group + 128, velocity);
        wr_long(c, group + 160, x);
        const auto screen = page + ((y & 0xff000u) | (x & 0xffff8u));
        wr_long(c, screen, rd_long(c, group));
        wr_long(c, screen + 0x1000, rd_long(c, group + 32));
        wr_long(c, screen + 0x2000, rd_long(c, group + 64));
    }
    c->st_rest |= interrupt_enable;
    return returns(c);
}
} // namespace

bool register_dcs_logo(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    logo = {s("DCS_PAL"), s("page_addr"), s("DCS_BIT_TABLE")};
    const auto spin = s("ADD_PIXEL_ROT"), fall = s("ADD_PIXEL_VEL");
    if (!error.empty()) return false;
    if (!gsp_native_register(spin, 1, spin_logo, "DCS rotating pixels") ||
        !gsp_native_register(fall, 1, fall_logo, "DCS falling pixels")) {
        error = "cannot register DCS logo";
        return false;
    }
    return true;
}
} // namespace wwf::game

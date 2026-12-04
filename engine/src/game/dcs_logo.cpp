// ATTRACT.ASM: draw the DCS logo groups into the current display page.
#include "game/dcs_logo_state.h"
#include "game/display.h"
#include "game/sound_port.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/screen_wipe.h"
#include "machine/machine.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
using namespace dcs_logo;
native::Probe paletteSetup("DCS logo: SET_UP_PAL"), spinning("DCS logo: a flying pixel group"),
              falling("DCS logo: a falling pixel group"), settled("DCS logo: a group at rest (no plot)"),
              bounced("DCS logo: a group bounces");

void set_dma_palette(gsp_t *c, uint32_t palette)
{
    native::hit(paletteSetup);
    // SET_UP_PAL waits for the hardware's longword read of DMACTRL to lose its sign bit.
    while (rd_long(c, eq::sys::DMACTRL) & 0x80000000u) {}
    auto address = eq::sys::DMAREGS;
    for (auto word : {0x01000100u, palette, 0x00040004u, 0u, 0x20000000u, 0xe0020000u}) {
        address -= 32;
        wr_long(c, address, word);
    }
}

struct LogoPixels {
    video::Surface bitmap;
    uint16_t bank;
    bool palette_plane;

    void write(gsp_t *c, uint32_t address, uint32_t pixels) const
    {
        const auto first = address / 8;
        if (first > static_cast<unsigned>(bitmap.w * bitmap.h) - 4) {
            wr_long(c, address, pixels);
            return;
        }
        for (unsigned pixel = 0; pixel < 4; ++pixel) {
            const auto color = static_cast<uint8_t>(pixels >> (pixel * 8));
            auto &output = bitmap.px[first + pixel];
            output = palette_plane ? static_cast<uint16_t>(color << 8 | (output & 0xffu)) :
                                     static_cast<uint16_t>(bank | color);
        }
    }
};

LogoPixels begin_logo_pixels(gsp_t *c, uint32_t palette)
{
    set_dma_palette(c, palette);
    auto &board = *machine::machine_of(c);
    const auto bank = static_cast<uint16_t>((board.dma[8] & 0xff) << 8);
    return {{board.fb.data(), machine::kBitmapW, machine::kBitmapH},
            bank, !(board.sysctrl & eq::sys::PALENB)};
}

uint32_t page_address(DisplayPage page)
{
    return (page.x << 3) | (page.y << 12);
}

void spin_logo(gsp_t *c, DisplayPage page, uint32_t palette)
{
    const auto pixels = begin_logo_pixels(c, palette);
    auto scanline = page_address(page) + 0x4c000u;
    auto group = logo.pixels;
    for (unsigned row = 0; row < kSpinRows; ++row, scanline += 0x2000) {
        for (unsigned col = 0; col < kSpinColumns; ++col, group += kSpinWords * 32) {
            native::hit(spinning);
            const auto velocity = rd_long(c, group + 96) + rd_long(c, group + 64);
            const auto x = rd_long(c, group + 128) + velocity;
            wr_long(c, group + 96, velocity);
            wr_long(c, group + 128, x);
            const auto screen = scanline + ((static_cast<int32_t>(x) >> 13) & 0xffff8u);
            pixels.write(c, screen, rd_long(c, group));
            pixels.write(c, screen + 0x1000, rd_long(c, group + 32));
        }
    }
}

void fall_logo(gsp_t *c, DisplayPage page, uint32_t palette)
{
    const auto pixels = begin_logo_pixels(c, palette);
    const auto origin = page_address(page);
    const auto interrupt_enable = c->st_rest & GSP_ST_IE;
    c->st_rest &= ~GSP_ST_IE;
    const uint32_t gravity = 0x1f0;
    auto group = logo.pixels;
    for (unsigned i = 0; i < kFallRows * kFallColumns; ++i, group += kFallWords * 32) {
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
        const auto screen = origin + ((y & 0xff000u) | (x & 0xffff8u));
        pixels.write(c, screen, rd_long(c, group));
        pixels.write(c, screen + 0x1000, rd_long(c, group + 32));
        pixels.write(c, screen + 0x2000, rd_long(c, group + 64));
    }
    c->st_rest |= interrupt_enable;
}

template<void (*Draw)(gsp_t *, DisplayPage, uint32_t)>
int enter_logo_overlay(gsp_t *c)
{
    Draw(c, {rd_word(c, logo.page), rd_word(c, logo.page + 16)}, rd_word(c, logo.palette));
    return returns(c);
}
} // namespace

bool is_dcs_logo_overlay(uint32_t address)
{
    const auto *entry = gsp_native_find_entry(address);
    return entry && ((address == scene.spin && entry->fn == enter_logo_overlay<spin_logo>) ||
                     (address == scene.fall && entry->fn == enter_logo_overlay<fall_logo>));
}

void draw_dcs_logo(gsp_t *c, uint32_t address, DisplayPage page)
{
    const auto palette = rd_word(c, logo.palette);
    if (address == scene.spin) spin_logo(c, page, palette);
    else fall_logo(c, page, palette);
}

int begin_dcs_logo(gsp_t *c)
{
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::dcs_logo);
}

bool try_start_dcs_logo(gsp_t *c, uint32_t parent)
{
    const auto *entry = gsp_native_find_entry(scene.entry);
    if (!entry || entry->fn != begin_dcs_logo || c->trace || c->block_profile) return false;
    push_process_return(c, parent);
    begin_dcs_logo(c);
    return true;
}

bool register_dcs_logo(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_port(s);
    logo = {s("DCS_PAL"), s("page_addr"), s("DCS_BIT_TABLE")};
    bind_random(s);
    bind_object_lists(s);
    bind_held_controls(s);
    scene = {s("DCS_LOGO"), s("dpageflip"), s("IRQSKYE"), s("dcslogo"),
             s("fade_up"), s("DISPLAYON"), s("AMODE_LOOPS"), s("WHICH_SCREEN"),
             s("ADD_PIXEL_ROT"), s("ADD_PIXEL_VEL"), s("DUMRETS"), s("nobutn1"), s("SETUP_ALL_PIX2"), s("PRCSLP"),
             s("ATTRACT::NO_BANG.wake"), s("ATTRACT::NEXT_X_PIXEL2.wake1"), s("ATTRACT::NEXT_X_PIXEL2.wake2"),
             s("ATTRACT::loop_it.wake1"), s("ATTRACT::loop_it.wake2"), s("ATTRACT::FLASH_WHITE.wake1"),
             s("ATTRACT::FLASH_WHITE.wake2"), s("ATTRACT::FLASH_WHITE.wake3"), s("WORLDTLX"), s("WORLDTLY")};
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(scene.spin, enter_logo_overlay<spin_logo>, "DCS logo") ||
        !gsp_native_register_entry(scene.fall, enter_logo_overlay<fall_logo>, "DCS logo")) {
        error = "cannot register DCS logo overlays";
        return false;
    }
    return register_dcs_logo_task(s);
}
} // namespace wwf::game

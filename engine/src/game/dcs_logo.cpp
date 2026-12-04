// ATTRACT.ASM: draw the DCS logo's rotating and falling groups into the current display page.
#include "game/display.h"
#include "game/cmos.h"
#include "game/sound_port.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/screen_wipe.h"
#include "machine/machine.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t palette, page, pixels; } logo;
native::Probe paletteSetup("DCS logo: SET_UP_PAL"), spinning("DCS logo: a flying pixel group"),
              falling("DCS logo: a falling pixel group"), settled("DCS logo: a group at rest (no plot)"),
              bounced("DCS logo: a group bounces");

native::Probe packed("DCS logo: packed pixel pair"), first_rows("DCS logo: top two rows"), third_row("DCS logo: third row");

// Each source pixel is five bits. The DMA table stores two palette indices in separate bytes.
void copy_pair(gsp_t *c)
{
    native::hit(packed);
    const auto source = c->r[A14];
    const auto first = rd_word(c, source);
    const auto second = rd_word(c, source + 5);
    c->r[A9] = (second & 31u) << 8;
    c->r[A0] = (first & 31u) | c->r[A9];
    gsp_st(c, c->r[A2], 0, c->r[A0]);
    c->r[A2] += c->fs[0];
    GSP_NZ(c, second); // The logical shifts preserve N from the second load.
    c->z = c->r[A0] == 0;
    c->c = c->v = 0;
}

void copy_row(gsp_t *c, uint32_t address)
{
    c->r[A14] = address;
    copy_pair(c);
    c->r[A14] += 10;
    copy_pair(c);
}

void copy_first_rows(gsp_t *c)
{
    native::hit(first_rows);
    copy_row(c, c->r[A8]);
    copy_row(c, c->r[A8] + c->r[A6]);
}

void copy_third_row(gsp_t *c)
{
    native::hit(third_row);
    copy_row(c, c->r[A8] + 2*c->r[A6]);
}

struct {
    uint32_t entry, flip, sky, image, fade, display, loops, screen;
    uint32_t spin, fall, noop, stop, after, sleep, build_spin, hide, begin_poll, poll, build_fall, black, next_flash, wait;
} scene;
native::Probe rotating_table("DCS logo: prepare rotating groups"), falling_table("DCS logo: prepare falling groups"),
              music("DCS logo: play opening sound"), early_exit("DCS logo: skip during rotation");

int delay(gsp_t *c, unsigned ticks, uint32_t wake)
{
    // MOVI sets N, Z and V before PRCSLP.
    GSP_NZ(c, ticks);
    c->v = 0;
    return sleep(c, scene.sleep, ticks, wake);
}

int open_logo(gsp_t *c)
{
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::dcs_logo);
}

int show_logo(gsp_t *c)
{
    wr_word(c, scene.flip, 1);
    wr_word(c, scene.sky, 0);
    c->r[A5] = gsp_add(c, c->r[A5], eq::game::CLSNEUT, 0);
    c->z = 1;
    if (!call_cpp<begin_world_object>(c, {{A0, 200u << 16}, {A1, 120u << 16}, {A2, scene.image},
                                          {A3, 0}, {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL}, {A6, 0}, {A7, 0}}))
        return 1;
    c->r[A0] = rd_word(c, c->r[A8] + eq::display::OPAL);
    wr_word(c, logo.palette, c->r[A0]);
    c->r[A10] = 0;
    c->r[A11] = 8;
    GSP_NZ(c, scene.fade);
    c->v = 0;
    if (!create(c, eq::game::FADE_PID, scene.fade)) return 1;
    c->r[A0] = 1;
    wr_word(c, scene.display, 1);
    if (!set_game_display_blank(c, false)) return 1;
    c->r[A0] = rd_word(c, scene.loops);
    gsp_sub(c, c->r[A0], 2, 0);
    if (c->n ^ c->v) {
        c->r[A0] = eq::audit::ADJMUSIC;
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
        if (!call_cpp<read_adjustment>(c)) return 1;
        if (c->z) {
            native::hit(music);
            set_result_flags(c, 1005);
            if (!call_sound_word(c, 1005)) return 1;
        }
    }
    return delay(c, 0x42, scene.build_spin);
}

// Both phases read the packed graphics after DMA has finished. SP is part of the random seed.
void start_table(gsp_t *c)
{
    c->r[B0 + 1] = eq::sys::DMACTRL;
    do {
        c->r[B0 + 2] = rd_long(c, c->r[B0 + 1]);
        GSP_NZ(c, c->r[B0 + 2]);
        c->v = 0;
    } while (c->n);
    gsp_push(c, gsp_get_st(c));
    c->st_rest &= ~GSP_ST_IE;
    gsp_push(c, c->r[A8]);
    c->r[A8] = rd_long(c, c->r[A8] + eq::display::OSAG) + eq::sys::IROM;
    c->r[A2] = logo.pixels;
}

void finish_table(gsp_t *c)
{
    c->r[A8] = gsp_pop(c);
    gsp_set_st(c, gsp_pop(c));
}

void append_long(gsp_t *c, uint32_t value)
{
    wr_long(c, c->r[A2], value);
    c->r[A2] += 32;
}

int prepare_rotation(gsp_t *c)
{
    native::hit(rotating_table);
    start_table(c);
    c->r[A6] = 186 * 5; // bit stride of the 5-bit logo
    c->r[A5] = 6u << 16;
    for (c->r[A11] = 44; c->r[A11]; --c->r[A11]) {
        c->r[A4] = 107u << 16;
        for (c->r[A10] = 31; c->r[A10]; --c->r[A10]) {
            { Frame frame(c); copy_first_rows(c); }
            const auto speed = draw_signed_random(c, 0x32000);
            c->r[A1] = 0u - gsp_sra(c, speed, 7);
            append_long(c, c->r[A1]);
            append_long(c, speed);
            append_long(c, c->r[A4]);
            c->r[A4] += c->r[A5];
            c->r[A8] += 30;
        }
        c->r[A8] += c->r[A6];
    }
    finish_table(c);
    return delay(c, 1, scene.hide);
}

int hide_sprite(gsp_t *c)
{
    const auto flags = c->r[A8] + eq::display::OFLAGS;
    c->r[A1] = rd_word(c, flags) | eq::display::M_NODISP;
    wr_word(c, flags, c->r[A1]);
    wr_long(c, scene.screen, scene.spin);
    return delay(c, 60, scene.begin_poll);
}

int end_logo(gsp_t *c)
{
    c->z = 1;
    if (!call_sound_word(c, 0)) return 1;
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = scene.after;
    return 1;
}

int poll_rotation(gsp_t *c)
{
    poll_held_controls(c);
    if (!c->z) {
        native::hit(early_exit);
        return end_logo(c);
    }
    if (--c->r[A10]) return sleep(c, scene.sleep, 1, scene.poll);
    wr_long(c, scene.screen, scene.noop);
    const auto flags = c->r[A8] + eq::display::OFLAGS;
    c->r[A1] = rd_word(c, flags) & (0xffffu ^ eq::display::M_NODISP);
    wr_word(c, flags, c->r[A1]);
    return delay(c, 10, scene.build_fall);
}

uint32_t falling_speed(gsp_t *c, unsigned range)
{
    gsp_push(c, c->r[A1]);
    const auto speed = draw_signed_random(c, range);
    c->r[A1] = gsp_pop(c);
    return speed;
}

int flash_white(gsp_t *c)
{
    wr_word(c, scene.sky, 0xffff);
    return delay(c, 1, scene.black);
}

int prepare_fall(gsp_t *c)
{
    native::hit(falling_table);
    start_table(c);
    c->r[A3] = 0x4c000;
    c->r[A6] = 3 * 186 * 5;
    c->r[A5] = 0x20;
    c->r[A7] = 0x4000;
    for (c->r[A11] = 21; c->r[A11]; --c->r[A11]) {
        c->r[A4] = 0x358;
        for (c->r[A10] = 46; c->r[A10]; --c->r[A10]) {
            { Frame frame(c); copy_first_rows(c); }
            { Frame frame(c); copy_third_row(c); }
            c->r[A8] += 20;
            append_long(c, falling_speed(c, 0xf));
            c->r[A0] = falling_speed(c, 0x2100) << 1;
            append_long(c, c->r[A0]);
            append_long(c, c->r[A4]);
            append_long(c, c->r[A3]);
            c->r[A4] += c->r[A5];
        }
        c->r[A8] += 10 + c->r[A6];
        c->r[A3] += c->r[A7];
    }
    finish_table(c);
    {
        Frame frame(c);
        if (!delete_object(c, c->r[A8])) return 1;
    }
    wr_long(c, scene.screen, scene.fall);
    c->r[A8] = 3;
    return flash_white(c);
}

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
    for (unsigned row = 0; row < 44; ++row, scanline += 0x2000) {
        for (unsigned col = 0; col < 31; ++col, group += 160) {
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

bool resume_dcs_logo(gsp_t *c, uint32_t parent)
{
    if (!scene.entry || parent != scene.stop || !gsp_native_find(scene.entry)) return false;
    end_logo(c);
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
    bind_screen_wipe(s, WipeCaller::dcs_logo, "DCS_LOGO", "ATTRACT::DCS_LOGO.after_wipeout", show_logo);
    scene = {s("DCS_LOGO"), s("dpageflip"), s("IRQSKYE"), s("dcslogo"),
             s("fade_up"), s("DISPLAYON"), s("AMODE_LOOPS"), s("WHICH_SCREEN"),
             s("ADD_PIXEL_ROT"), s("ADD_PIXEL_VEL"), s("DUMRETS"), s("nobutn1"), s("SETUP_ALL_PIX2"), s("PRCSLP"),
             s("ATTRACT::NO_BANG.wake"), s("ATTRACT::NEXT_X_PIXEL2.wake1"), s("ATTRACT::NEXT_X_PIXEL2.wake2"),
             s("ATTRACT::loop_it.wake1"), s("ATTRACT::loop_it.wake2"), s("ATTRACT::FLASH_WHITE.wake1"),
             s("ATTRACT::FLASH_WHITE.wake2"), s("ATTRACT::FLASH_WHITE.wake3")};
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {scene.entry, open_logo}, {scene.build_spin, prepare_rotation}, {scene.hide, hide_sprite},
        {scene.begin_poll, [](gsp_t *c) {
            c->r[A10] = 194;
            GSP_NZ(c, c->r[A10]);
            c->v = 0;
            return sleep(c, scene.sleep, 1, scene.poll);
        }}, {scene.poll, poll_rotation}, {scene.build_fall, prepare_fall},
        {scene.black, [](gsp_t *c) { wr_word(c, scene.sky, 0); return delay(c, 1, scene.next_flash); }},
        {scene.next_flash, [](gsp_t *c) {
            return --c->r[A8] ? flash_white(c) : sleep(c, scene.sleep, 30, scene.wait);
        }},
        {scene.wait, [](gsp_t *c) { c->r[A10] = 100; return start_attract_button_wait(c, scene.stop); }},
        {scene.spin, enter_logo_overlay<spin_logo>}, {scene.fall, enter_logo_overlay<fall_logo>},
        {s("SETUP_TWO_PIX"), [](gsp_t *c){ copy_pair(c); return returns(c); }},
        {s("SETUP_ALL_PIX1"), [](gsp_t *c){ copy_first_rows(c); return returns(c); }},
        {s("SETUP_ALL_PIX2"), [](gsp_t *c){ copy_third_row(c); return returns(c); }}
    };
    if (!error.empty()) return false;
    for (auto [addr, fn] : entries) if (!gsp_native_register_entry(addr, fn, "DCS logo")) {
        error = "cannot register DCS logo";
        return false;
    }
    return true;
}
} // namespace wwf::game

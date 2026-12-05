// Keep the original layout of the registers and status for the reference DCS entries.
#include "game/button_wait.h"
#include "game/dcs_logo_state.h"
#include "game/display.h"
#include "game/cmos.h"
#include "game/sound_port.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/screen_wipe.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
using namespace dcs_logo;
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

int delay(gsp_t *c, unsigned ticks, uint32_t wake)
{
    // MOVI sets N, Z and V before PRCSLP.
    GSP_NZ(c, ticks);
    c->v = 0;
    return sleep(c, scene.sleep, ticks, wake);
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

} // namespace

bool resume_dcs_logo(gsp_t *c, uint32_t parent)
{
    if (!scene.entry || parent != scene.stop || !find_native(scene.entry)) return false;
    end_logo(c);
    return true;
}

bool register_dcs_logo_task(const Symbols &s)
{
    bind_screen_wipe(s, WipeCaller::dcs_logo, "DCS_LOGO", "ATTRACT::DCS_LOGO.after_wipeout", show_logo);
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {scene.entry, begin_dcs_logo}, {scene.build_spin, prepare_rotation}, {scene.hide, hide_sprite},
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
        {scene.wait, [](gsp_t *c) { return start_attract_button_wait(c, scene.stop, 100); }},
        {s("SETUP_TWO_PIX"), [](gsp_t *c){ copy_pair(c); return returns(c); }},
        {s("SETUP_ALL_PIX1"), [](gsp_t *c){ copy_first_rows(c); return returns(c); }},
        {s("SETUP_ALL_PIX2"), [](gsp_t *c){ copy_third_row(c); return returns(c); }}
    };
    if (!s.error.empty()) return false;
    for (auto [addr, fn] : entries) if (!register_native_entry(addr, fn, "DCS logo")) {
        s.error = "cannot register DCS logo";
        return false;
    }
    return true;
}
} // namespace wwf::game

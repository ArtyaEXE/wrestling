#include "game/cmos.h"
#include "game/dcs_logo_state.h"
#include "game/display.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/screen_wipe.h"
#include "game/sound_port.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
using namespace dcs_logo;
namespace D = eq::display;
namespace S = eq::sys;

uint32_t unpack_pair(uint32_t source)
{
    return (source & 31u) | ((source & (31u << 5)) << 3);
}

uint32_t unpack_row(gsp_t *c, uint32_t source)
{
    const auto bits = gsp_rd(c, source, 20);
    native::hit(packed);
    native::hit(packed);
    return unpack_pair(bits) | (unpack_pair(bits >> 10) << 16);
}

struct GroupWriter {
    uint32_t cursor;
    uint32_t last_pair_high = 0;

    void append(gsp_t *c, uint32_t value)
    {
        wr_long(c, cursor, value);
        cursor += 32;
    }

    void copy_row(gsp_t *c, uint32_t source)
    {
        const auto row = unpack_row(c, source);
        append(c, row);
        last_pair_high = (row >> 16) & 0xff00u;
    }

    void copy_first_rows(gsp_t *c, uint32_t source, uint32_t stride)
    {
        native::hit(first_rows);
        copy_row(c, source);
        copy_row(c, source + stride);
    }

    void copy_third_row(gsp_t *c, uint32_t source, uint32_t stride)
    {
        native::hit(third_row);
        copy_row(c, source + 2 * stride);
    }
};

uint32_t start_table(gsp_t *c)
{
    uint32_t dma;
    do { dma = rd_long(c, S::DMACTRL); } while (static_cast<int32_t>(dma) < 0);
    set_result_flags(c, dma);
    const auto status = gsp_get_st(c);
    c->st_rest &= ~GSP_ST_IE;
    return status;
}

ProcessLocals table_finished(gsp_t *c, uint32_t status, ProcessLocals locals, const GroupWriter &writer)
{
    gsp_set_st(c, status);
    locals.a9 = writer.last_pair_high;
    locals.a10 = 0;
    locals.a11 = 0;
    return locals;
}

int delay(gsp_t *c, unsigned ticks, uint32_t wake, const ProcessLocals &locals)
{
    set_result_flags(c, ticks);
    return sleep_task(c, scene.sleep, ticks, wake, locals);
}

int show_logo(gsp_t *c)
{
    const auto parent = Process(c).base;
    auto locals = current_process_locals(c);
    wr_word(c, scene.flip, 1);
    wr_word(c, scene.sky, 0);
    const auto x = (200u << 16) + rd_long(c, scene.world_x);
    const auto y = (120u << 16) + rd_long(c, scene.world_y);
    // BEGINOBJW combines the inherited object ID with its class.
    const auto id = c->r[A5] + eq::game::CLSNEUT;
    const auto sprite = create_foreground_sprite(c, parent, {scene.image, S::DMAWNZ | D::M_SCRNREL, id, x, y, 0, 0, 0});
    if (!sprite) return 1;
    wr_word(c, logo.palette, rd_word(c, *sprite + D::OPAL));
    locals.a8 = *sprite;
    locals.a10 = 0;
    locals.a11 = 8;
    set_result_flags(c, scene.fade);
    if (!spawn_process(c, parent, eq::game::FADE_PID, scene.fade, locals) &&
        !create_child_with_diagnostics(c, parent, eq::game::FADE_PID, scene.fade, locals, 0)) return 1;
    wr_word(c, scene.display, 1);
    if (!set_game_display_blank(c, false)) return 1;
    if (static_cast<int32_t>(rd_word(c, scene.loops)) < 2 && !cabinet_adjustment(c, eq::audit::ADJMUSIC)) {
        native::hit(music);
        if (!call_sound_word(c, 1005)) return 1;
    }
    return delay(c, 0x42, scene.build_spin, locals);
}

int prepare_rotation(gsp_t *c)
{
    native::hit(rotating_table);
    const auto locals = read_process_task(c).locals;
    const auto status = start_table(c);
    auto source = rd_long(c, locals.a8 + D::OSAG) + S::IROM;
    GroupWriter writer{logo.pixels};
    for (unsigned row = 0; row < kSpinRows; ++row) {
        for (unsigned col = 0; col < kSpinColumns; ++col) {
            writer.copy_first_rows(c, source, kSourcePitch);
            // RNDRNGS mixed the stack address past two saved words and its return.
            const auto speed = draw_signed_random(c, 0x32000, 96);
            const auto acceleration = 0u - static_cast<uint32_t>(static_cast<int32_t>(speed) >> 7);
            writer.append(c, acceleration);
            writer.append(c, speed);
            writer.append(c, (107u + col * 6u) << 16);
            source += 30;
        }
        source += kSourcePitch;
    }
    return delay(c, 1, scene.hide, table_finished(c, status, locals, writer));
}

void hide_sprite(gsp_t *c, uint32_t sprite, bool hidden)
{
    const auto address = sprite + D::OFLAGS;
    const auto flags = rd_word(c, address);
    wr_word(c, address, hidden ? flags | D::M_NODISP : flags & ~D::M_NODISP);
}

int start_rotation(gsp_t *c)
{
    const auto locals = read_process_task(c).locals;
    hide_sprite(c, locals.a8, true);
    wr_long(c, scene.screen, scene.spin);
    return delay(c, 60, scene.begin_poll, locals);
}

int end_logo(gsp_t *c)
{
    c->z = 1;
    if (!call_sound_word(c, 0)) return 1;
    const auto return_slot = c->r[A12];
    const auto parent = rd_long(c, return_slot);
    c->r[A12] = return_slot + 32;
    c->r[A7] = scene.after;
    if (!resume_attract_after_dcs_logo(c, parent)) c->pc = parent;
    return 1;
}

int begin_rotation_poll(gsp_t *c)
{
    auto locals = read_process_task(c).locals;
    locals.a10 = 254 - 60;
    set_result_flags(c, locals.a10);
    return sleep_task(c, scene.sleep, 1, scene.poll, locals);
}

int poll_rotation(gsp_t *c)
{
    auto locals = read_process_task(c).locals;
    if (poll_held_controls(c)) {
        native::hit(early_exit);
        return end_logo(c);
    }
    if (--locals.a10) return sleep_task(c, scene.sleep, 1, scene.poll, locals);
    wr_long(c, scene.screen, scene.noop);
    hide_sprite(c, locals.a8, false);
    return delay(c, 10, scene.build_fall, locals);
}

int flash_white(gsp_t *c, const ProcessLocals &locals)
{
    wr_word(c, scene.sky, 0xffff);
    return delay(c, 1, scene.black, locals);
}

int prepare_fall(gsp_t *c)
{
    native::hit(falling_table);
    auto locals = read_process_task(c).locals;
    const auto status = start_table(c);
    auto source = rd_long(c, locals.a8 + D::OSAG) + S::IROM;
    GroupWriter writer{logo.pixels};
    constexpr unsigned stride = 3 * kSourcePitch;
    for (unsigned row = 0; row < kFallRows; ++row) {
        for (unsigned col = 0; col < kFallColumns; ++col) {
            writer.copy_first_rows(c, source, stride);
            writer.copy_third_row(c, source, stride);
            // The falling group draws each saved A1 in addition to the two table saves.
            writer.append(c, draw_signed_random(c, 0xf, 128));
            writer.append(c, draw_signed_random(c, 0x2100, 128) << 1);
            writer.append(c, 0x358u + col * 0x20u);
            writer.append(c, 0x4c000u + row * 0x4000u);
            source += 20;
        }
        source += 10 + stride;
    }
    locals = table_finished(c, status, locals, writer);
    if (!remove_foreground_object(c, locals.a8)) return 1;
    wr_long(c, scene.screen, scene.fall);
    locals.a8 = 3;
    return flash_white(c, locals);
}

int flash_black(gsp_t *c)
{
    wr_word(c, scene.sky, 0);
    return delay(c, 1, scene.next_flash, read_process_task(c).locals);
}

int next_flash(gsp_t *c)
{
    auto locals = read_process_task(c).locals;
    return --locals.a8 ? flash_white(c, locals) : sleep_task(c, scene.sleep, 30, scene.wait, locals);
}

int wait_for_skip(gsp_t *c)
{
    auto locals = read_process_task(c).locals;
    locals.a10 = 100;
    publish_process_locals(c, locals);
    return start_attract_button_wait(c, scene.stop);
}

// Numeric entries remain available to the legacy diagnostics. Only they publish the pixel helper's registers.
void copy_legacy_pair(gsp_t *c, uint32_t source)
{
    native::hit(packed);
    const auto second = rd_word(c, source + 5);
    const auto bits = (rd_word(c, source) & 31u) | ((second & 31u) << 5);
    const auto value = unpack_pair(bits);
    c->r[A9] = value & 0xff00u;
    c->r[A0] = value;
    gsp_st(c, c->r[A2], 0, value);
    c->r[A2] += c->fs[0];
    GSP_NZ(c, second);
    c->z = value == 0;
    c->c = c->v = 0;
}

void copy_legacy_row(gsp_t *c, uint32_t source)
{
    copy_legacy_pair(c, source);
    c->r[A14] = source + 10;
    copy_legacy_pair(c, source + 10);
}

int legacy_pair(gsp_t *c)
{
    copy_legacy_pair(c, c->r[A14]);
    return returns(c);
}

int legacy_first_rows(gsp_t *c)
{
    native::hit(first_rows);
    copy_legacy_row(c, c->r[A8]);
    copy_legacy_row(c, c->r[A8] + c->r[A6]);
    return returns(c);
}

int legacy_third_row(gsp_t *c)
{
    native::hit(third_row);
    copy_legacy_row(c, c->r[A8] + 2 * c->r[A6]);
    return returns(c);
}
} // namespace

bool resume_dcs_logo(gsp_t *c, uint32_t parent)
{
    if (!scene.entry || parent != scene.stop || !gsp_native_find(scene.entry)) return false;
    end_logo(c);
    return true;
}

bool register_dcs_logo_task(const Symbols &s)
{
    bind_screen_wipe(s, WipeCaller::dcs_logo, "DCS_LOGO", "ATTRACT::DCS_LOGO.after_wipeout", show_logo);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {scene.entry, begin_dcs_logo}, {scene.build_spin, prepare_rotation}, {scene.hide, start_rotation},
        {scene.begin_poll, begin_rotation_poll}, {scene.poll, poll_rotation}, {scene.build_fall, prepare_fall},
        {scene.black, flash_black}, {scene.next_flash, next_flash}, {scene.wait, wait_for_skip},
        {s("SETUP_TWO_PIX"), legacy_pair}, {s("SETUP_ALL_PIX1"), legacy_first_rows}, {s("SETUP_ALL_PIX2"), legacy_third_row}
    };
    if (!s.error.empty()) return false;
    for (const auto &[address, entry] : entries) {
        if (!gsp_native_register_entry(address, entry, "DCS logo")) {
            s.error = "cannot register DCS logo tasks";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

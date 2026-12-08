// DISPLAY.ASM: the DMA interrupt consumes one display command and returns to the interrupted code.
#include "game/display.h"
#include "game/display_state.h"
#include "game/state_access.h"
#include "game/dirq.h"
#include "game/objects.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include "game/native_entries.h"
#include "game/processor_state.h"
#include "game/vector_table.h"

namespace wwf::game {
namespace {
uint32_t dma_irq, object_trap_return, background_trap_return;
native::Probe direct_dma_irq("frame: DMA interrupt returned directly");
native::Probe p_ol("dma_objlst2d: an object"), p_ol_nodisp("dma_objlst2d: not displayed"),
    p_ol_world("dma_objlst2d: world relative"), p_ol_bobj("dma_objlst2d: background object"),
    p_ol_flip("dma_objlst2d: flipped"), p_ol_clip("dma_objlst2d: clipped"), p_ol_out("dma_objlst2d: clipped away"),
    p_ol_zc("dma_objlst2d: clipped, zero compression (no skip)"), p_ol_narrow("dma_objlst2d: clipped to 8 wide or less"),
    p_ol_skip("dma_objlst2d: clipped: skip into the image"), p_ol_start("dma_objlst2d: blitter idle: trap 1"),
    p_ol_busy("dma_objlst2d: queued behind others");
native::Probe p_bg("dma_background: a block"), p_bg_vflip("dma_background: vertically flipped");


native::Probe next_entry("dma_irq: next queue entry to the blitter"), empty("dma_irq: queue empty: DMA interrupt off"),
    bus("dma_irq: register writes"),
    native_command("frame: C++ draw command submitted");

uint32_t queue_top(const gsp_t *c)
{
    return c->draw_ram_base + DrawQueue::frame_capacity * DrawCommand::bits;
}

DrawQueue *frame_queue(gsp_t *c)
{
    if (!c->draw_ram_base) return nullptr;
    auto &queue = machine::machine_of(c)->draws;
    if (!queue.active) return nullptr;
    if (c->r[B0 + 12] == eq::sys::DMAREGS &&
        c->r[B0 + 14] == queue_top(c) - queue.next * DrawCommand::bits &&
        c->r[B0 + 13] == queue.legacy_count())
        return &queue;
    // An original entry or a diagnostic edited the legacy cursors.
    queue.active = false;
    return nullptr;
}

void consume_command(gsp_t *c, DrawQueue &queue)
{
    auto &m = *machine::machine_of(c);
    const auto &command = queue.frame_command(queue.next++);
    c->r[B0 + 14] = queue_top(c) - queue.next * DrawCommand::bits;
    submit_draw(m, command);
    c->r[B0 + 13] = queue.legacy_count();
    native::hit(native_command);
    if (queue.pending()) native::hit(next_entry);
    else {
        native::hit(empty);
        c->io[0x11] &= static_cast<uint16_t>(~GSP_INT_X1);
    }
}

void consume_dma(gsp_t *c)
{
    if (auto *queue = frame_queue(c); queue && queue->pending() && c->fs[1] == 32) {
        consume_command(c, *queue);
        return;
    }
    // B12, B13 and B14 are the display queue's persistent destination, pending count minus one and read cursor.
    auto &destination = c->r[B0 + 12], &remaining = c->r[B0 + 13], &cursor = c->r[B0 + 14];
    native::hit(bus);
    // In particular, overlapping addresses observe earlier writes. Control is written last.
    for (unsigned i = 0; i < DrawCommand::pairs; ++i) {
        cursor -= c->fs[1];
        const auto value = load_field(c, cursor, 1);
        destination -= c->fs[1];
        store_field(c, destination, 1, value);
    }
    destination += DrawCommand::bits;
    if (static_cast<int32_t>(--remaining) < 0) {
        native::hit(empty);
        write_raw(c, eq::gsp::INTENB + 1, 1, destination & 1u);
        remaining = UINT32_MAX;
    } else {
        native::hit(next_entry);
    }
}

int consume_entry(gsp_t *c)
{
    consume_dma(c);
    set_status(c, pop_word(c));
    set_program_counter(c, pop_word(c));
    return 1;
}
} // namespace

namespace {
namespace D = eq::display;
uint32_t xy(uint32_t x, uint32_t y) { return (x & 0xffffu) | (y << 16); }
int x_coord(uint32_t v) { return static_cast<int16_t>(v); }
int y_coord(uint32_t v) { return static_cast<int16_t>(v >> 16); }

// The command as the blitter receives it before the classic clip, for the wide picture (machine.h, core_machine.cpp).
// position, size, control, source, palette and scale are the object's own values: the flip and page adjustments are
// the same ones the clip's tail makes, only without the clip. The game's registers and flags are left as they were.
// flags is the object's own word (r[A1]): a match's screen-relative sprites are its HUD, which the wide picture pins
// to its edges (core_machine.cpp and player.cpp, in a match only); the arena's objects are drawn by the camera.
void record_wide(gsp_t *c, uint32_t position, uint32_t size, uint32_t control, uint32_t source, uint32_t palette,
                 uint32_t scale, uint32_t flags, bool background, bool flip_x, bool flip_y, uint32_t slot)
{
    auto &m = *machine::machine_of(c);
    if (!m.wide_draw) return;
    const uint32_t n = c->n, v = c->v, z = c->z, carry = c->c;
    if (flip_x) position = gsp_addxy(c, position, static_cast<uint16_t>(size - 1));
    if (flip_y) position = gsp_addxy(c, position, xy(0, static_cast<uint16_t>((size >> 16) - 1)));
    position = gsp_addxy(c, position, c->r[B0 + 2]);
    m.wide_draw(m.user, machine::WideCommand{
                            DrawCommand{(control >> 16) | (control << 16), source, position, size, palette, scale},
                            static_cast<uint16_t>(flags), background, false,
                            static_cast<uint16_t>(background ? 0 : rd_word(c, slot + D::OID))});
    c->n = static_cast<uint8_t>(n);
    c->v = static_cast<uint8_t>(v);
    c->z = static_cast<uint8_t>(z);
    c->c = static_cast<uint8_t>(carry);
}

// A8 through A12 hold the object's hardware fields across the trap and on return to DISPLAY.
bool prepare_sprite(gsp_t *c, uint32_t slot, bool background)
{
    auto &r = c->r;
    auto &size = r[A9], &position = r[A10], &source = r[A11], &control = r[A12];
    const auto *sprite = c->fs[0] == 16 && r[B0 + 5] == D::OFLAGS ? scene_object(c, slot) : nullptr;
    const auto raw_flags = sprite ? sprite->flags.get() : 0;
    const auto flags = c->fe[0] ? gsp_sext(raw_flags, 16) : raw_flags;
    native::hit(background ? p_bg : p_ol);
    if (!background) {
        r[A1] = sprite ? flags : rd_word(c, slot + D::OFLAGS);
        if (r[A1] & D::M_NODISP) { native::hit(p_ol_nodisp); return false; }
        r[A5] = sprite ? sprite->scale.get() : rd_long(c, slot + D::OSCALE);
    }
    if (sprite) {
        r[A1] = flags;
        control = uint32_t(sprite->control.get()) | (uint32_t(sprite->source_offset.get()) << 16);
        source = sprite->source.get();
        size = sprite->size.get();
        r[A8] = uint32_t(sprite->palette.get()) | (uint32_t(sprite->color.get()) << 16);
        position = xy(sprite->x.integer.get(), sprite->y.integer.get());
    } else {
        const auto fields = slot + r[B0 + 5];
        r[A1] = rd_word(c, fields);
        const auto data = fields + c->fs[0];
        control = rd_long(c, data);
        source = rd_long(c, data + 32);
        size = rd_long(c, data + 64);
        r[A8] = rd_long(c, data + 96);
        position = xy(rd_word(c, slot + D::OXPOS), rd_long(c, slot + D::OYVAL) >> 16);
    }
    if (!(r[A1] & D::M_SCRNREL)) {
        native::hit(p_ol_world);
        r[A6] = r[B0 + 4];
        position = gsp_subxy(c, position, r[A6]);
    }
    const bool flip_x = (control & D::M_FLIPH) != 0;
    const bool flip_y = background && (control & D::M_FLIPV);
    if (!background && !(r[A1] & D::M_BOBJ)) {
        auto offset = sprite ? sprite->draw_offset() : rd_long(c, slot + D::ODOFF);
        if (flip_x) {
            native::hit(p_ol_flip);
            offset = xy(size - 1 - offset, offset >> 16);
        }
        position = gsp_subxy(c, position, offset);
    } else if (!background) {
        native::hit(p_ol_bobj);
    }
    // The object as submitted, before the classic clip the next lines apply: the wide picture draws the whole arena
    // from it (core_machine.cpp), so objects the clip cuts off or drops entirely are still there.
    record_wide(c, position, size, control, source, r[A8], r[A5], r[A1], background, flip_x, flip_y, slot);
    const auto bottom_right = gsp_subxy(c, gsp_addxy(c, position, size), r[A13]);
    const auto right = std::max(0, x_coord(bottom_right)), bottom = std::max(0, y_coord(bottom_right));
    r[B0] = xy(right, bottom);
    r[A7] = gsp_subxy(c, r[A14], position);
    const auto left = std::max(0, x_coord(r[A7])), top = std::max(0, y_coord(r[A7]));
    const bool compressed = (control & 128) != 0;
    if (!compressed) position = gsp_addxy(c, position, xy(left, top));
    r[A3] = xy(left, top);
    r[A2] = gsp_add(c, r[B0], r[A3], 0);
    if (r[A2]) {
        native::hit(p_ol_clip);
        r[A6] = size;
        size = gsp_subxy(c, size, r[A2]);
        if (x_coord(size) <= 0 || y_coord(size) <= 0) { native::hit(p_ol_out); return false; }
        if (compressed) {
            native::hit(p_ol_zc);
            size = r[A6];
        } else {
            if (static_cast<uint16_t>(r[A2])) {
                r[A1] = gsp_sub(c, static_cast<uint16_t>(size), 8, 0);
                if (static_cast<int32_t>(r[A1]) <= 0) { native::hit(p_ol_narrow); return false; }
            }
            native::hit(p_ol_skip);
            const auto width = static_cast<uint16_t>(r[A6]);
            size = xy(width, size >> 16);
            const auto skip_x = flip_x ? right : left;
            if (flip_x) position = gsp_subxy(c, position, static_cast<unsigned>(left + right));
            const auto skip_y = flip_y ? bottom : top;
            if (skip_y) r[A6] = width;
            const auto depth = (control >> 12) & 7u;
            r[A3] = (skip_y * static_cast<uint32_t>(width) + skip_x) * (depth ? depth : 8);
            source += r[A3];
            r[A2] <<= 16;
            control = gsp_addxy(c, control, r[A2]);
        }
    }
    if (flip_x) position = gsp_addxy(c, position, static_cast<uint16_t>(size - 1));
    if (flip_y) {
        native::hit(p_bg_vflip);
        position = gsp_addxy(c, position, xy(0, (size >> 16) - 1));
    }
    r[A1] = r[B0 + 2];
    position = gsp_addxy(c, position, r[A1]);
    control = (control >> 16) | (control << 16);
    return true;
}
} // namespace

bool enqueue_sprite(gsp_t *c, uint32_t trap_return)
{
    auto &r = c->r;
    const auto previous = append_display_command(c, {r[A12], r[A11], r[A10], r[A9], r[A8], r[A5]});
    const auto remaining = gsp_add(c, previous, 1, 0);
    if (static_cast<int32_t>(previous) >= 0) { native::hit(p_ol_busy); return true; }
    set_status(c, status(c) & ~GSP_ST_IE);
    r[A1] = 1;
    write_raw(c, eq::gsp::INTENB + 1, 1, 1);
    c->fs[0] = 16;
    c->fe[0] = 1;
    r[B0] = rd_word(c, r[B0 + 11]);
    const auto remaining_status = static_cast<int32_t>(r[B0]) < 0 ? r[B0] : remaining;
    GSP_NZ(c, remaining_status);
    c->v = 0;
    if (static_cast<int32_t>(remaining_status) >= 0) {
        native::hit(p_ol_start);
        if (!start_dma_interrupt(c, trap_return)) return false;
    }
    set_status(c, status(c) | GSP_ST_IE);
    return true;
}

uint32_t append_display_command(gsp_t *c, const DrawCommand &command)
{
    auto &cursor = c->r[A4], &count = c->r[B0 + 13];
    const auto previous = count;
    if (auto *queue = frame_queue(c)) {
        if (queue->submitted < DrawQueue::frame_capacity &&
            cursor == queue_top(c) - queue->submitted * DrawCommand::bits) {
            queue->frame_command(queue->submitted++) = command;
            cursor -= DrawCommand::bits;
            count = queue->legacy_count();
            return previous;
        }
        queue->active = false;
    }
    for (unsigned i = DrawCommand::pairs; i > 0; --i) {
        cursor -= 32;
        wr_long(c, cursor, command.get(static_cast<DrawCommand::Pair>(i - 1)));
    }
    ++count;
    return previous;
}

uint32_t display_queue_count(gsp_t *c)
{
    const auto *queue = frame_queue(c);
    return queue ? queue->legacy_count() : c->r[B0 + 13];
}

void discard_display_queue(gsp_t *c)
{
    if (c->draw_ram_base) machine::machine_of(c)->draws.active = false;
    c->r[B0 + 13] = UINT32_MAX;
}

bool queue_display_list(gsp_t *c, bool background)
{
    if (background) c->r[A5] = xy(256, 256);
    auto &link = c->r[A0];
    while ((link = next_object_slot(c, link)) != 0) {
        if (prepare_sprite(c, link, background) &&
            !enqueue_sprite(c, background ? background_trap_return : object_trap_return)) return false;
    }
    GSP_NZ(c, link);
    c->v = 0;
    return true;
}

bool deliver_dma(gsp_t *c, uint32_t return_pc)
{
    if (machine::machine_of(c)->process_frame.phase != ProcessFrame::disabled && !c->trace && !c->block_profile &&
        c->fs[1] == 32) {
        if (auto *queue = frame_queue(c); queue && queue->pending()) {
            consume_command(c, *queue);
            set_program_counter(c, return_pc);
            native::hit(direct_dma_irq);
            return true;
        }
    }
    const auto cursor = c->r[B0 + 14], sp = stack_pointer(c);
    if (machine::machine_of(c)->process_frame.phase == ProcessFrame::disabled ||
        c->trace || c->block_profile || c->fs[1] != 32 || c->r[B0 + 12] != eq::sys::DMAREGS ||
        (sp & 31) || sp < machine::kRamBase + 64 || sp > machine::kRamEnd ||
        cursor < machine::kRamBase + DrawCommand::bits || cursor > machine::kRamEnd ||
        (cursor > sp - 64 && cursor - DrawCommand::bits < sp) ||
        trap_target(c, 1) != dma_irq) return false;
    const auto *entry = find_native_entry(dma_irq);
    if (!entry || entry->fn != consume_entry) return false;
    const auto saved_status = status(c);
    set_program_counter(c, dma_irq);
    set_status(c, saved_status & ~(GSP_ST_IE | GSP_ST_PBX));
    set_stack_pointer(c, stack_pointer(c) - 64);
    consume_dma(c);
    set_stack_pointer(c, sp);
    set_status(c, saved_status);
    set_program_counter(c, return_pc);
    native::hit(direct_dma_irq);
    return true;
}

// Completing one sprite may request the next. Stop before a higher-priority
// interrupt or a queue that requires the board's full interrupt frame.
bool drain_pending_dma(gsp_t *c, uint32_t return_pc)
{
    while (gsp_irq_ready(c)) {
        const auto pending = c->io[0x11] & c->io[0x12];
        if ((pending & (GSP_INT_HI | GSP_INT_DI | GSP_INT_WV)) || !(pending & GSP_INT_X1) ||
            !deliver_dma(c, return_pc))
            return false;
        if (c->stop) return false;
    }
    return true;
}

bool service_display_interrupts(gsp_t *c, uint32_t return_pc)
{
    if (drain_pending_dma(c, return_pc)) return true;
    return !c->stop && service_interrupt(c, return_pc);
}

bool start_dma_interrupt(gsp_t *c, uint32_t return_pc)
{
    if (deliver_dma(c, return_pc)) return true;
    trap(c, 1, return_pc);
    if (program_counter(c) != dma_irq) return false;
    consume_entry(c);
    return program_counter(c) == return_pc;
}

namespace {
struct {
    uint32_t on, special, page_addr, main_top, manual_cursor, manual_end;
    uint32_t world_x, world_y, world, min_corner, max_corner, top_left, bottom_right;
    uint32_t background, objects, present, which_screen, after_screen, after_manual, halt, game_state;
    uint32_t first_line, line_start, horizontal_lines, vertical_lines;
} frame;
struct { uint32_t scroll_x, scroll_y, callback, first, free, bits, idle_screen; } reset;
native::Probe manual_full("QDMAN: manual queue full"), manual_append("QDMAN: unscaled command queued");
native::Probe clear_slots("clear_objs: initialize object pool"), clear_bits("ZERO_BITS: clear background bitmap");
native::Probe frame_draw("DISPLAY"), display_off("DISPLAY: display off"), special_page("DISPLAY: special screen (page 1)"),
    page_one("DISPLAY: page 1"), manual("DISPLAY: manual DMA queue copied"), manual_start("DISPLAY: manual DMA: trap 1"),
    native_output("DISPLAY: direct frame output"),
    halted("DISPLAY: halted: no velocities"), velocity("vel_add: an object"), flip_off("dpageflip_off: page 0 shown");

machine::WidePage describe_wide_page(gsp_t *c, bool special_screen)
{
    const auto callback = rd_long(c, frame.which_screen);
    const auto top = rd_long(c, frame.top_left), bottom = rd_long(c, frame.bottom_right);
    machine::WidePage page;
    page.game_state = static_cast<int>(rd_word(c, frame.game_state));
    page.use_native_picture = special_screen || callback != reset.idle_screen || top != 0 || bottom != 0;
    page.top = y_coord(top);
    page.bottom = 254 + y_coord(bottom);

    if (callback == frame.horizontal_lines) {
        const auto start = rd_long(c, frame.line_start);
        if (start == frame.first_line || start == frame.first_line + 64) {
            page.bar_count = 6;
            for (unsigned i = 0; i < page.bar_count; ++i) {
                const auto record = start + i * 64;
                page.bars[i] = {y_coord(rd_long(c, record)), static_cast<int>(i * 43),
                                y_coord(rd_long(c, record + 32)), 43};
            }
        }
    } else if (callback == frame.vertical_lines) {
        page.bar_count = 8;
        for (unsigned i = 0; i < page.bar_count; ++i) {
            const auto record = frame.first_line + i * 64;
            page.bars[i] = {static_cast<int>(i * 50), y_coord(rd_long(c, record)), 50,
                            y_coord(rd_long(c, record + 32))};
        }
    }
    return page;
}

// The fields are consecutive longs in the object record. The final X addition supplies carry to the caller.
void advance_positions(gsp_t *c)
{
    auto &r = c->r;
    while ((r[A0] = next_object_slot(c, r[A0])) != 0) {
        native::hit(velocity);
        auto *sprite = scene_object(c, r[A0]);
        r[A7] = sprite ? sprite->velocity_x.get() : rd_long(c, r[A0] + D::OXVEL);
        r[A6] = sprite ? sprite->velocity_y.get() : rd_long(c, r[A0] + D::OYVEL);
        r[A5] = sprite ? sprite->velocity_z.get() : rd_long(c, r[A0] + D::OZVEL);
        r[A2] = (sprite ? sprite->z.get() : rd_long(c, r[A0] + D::OZVAL)) + r[A5];
        r[A3] = (sprite ? sprite->y.get() : rd_long(c, r[A0] + D::OYVAL)) + r[A6];
        r[A4] = gsp_add(c, sprite ? sprite->x.get() : rd_long(c, r[A0] + D::OXVAL), r[A7], 0);
        r[A1] = r[A0] + D::OZVAL + 32;
        if (sprite && c->fs[1] == 32) {
            sprite->z.set(r[A2]);
            sprite->y.set(r[A3]);
            sprite->x.set(r[A4]);
            r[A1] -= 3 * 32;
        } else {
            for (int reg : {A2, A3, A4}) {
                r[A1] -= c->fs[1];
                store_field(c, r[A1], 1, r[reg]);
            }
        }
    }
    GSP_NZ(c, 0u);
    c->v = 0;
}

} // namespace

// QDMAN pushes a six-long draw command onto the descending manual display queue.
void queue_unscaled_draw(gsp_t *c)
{
    auto &r = c->r;
    auto &queue = machine::machine_of(c)->draws;
    const bool native_cursor = c->draw_ram_base && c->fs[1] == 32;
    r[A14] = native_cursor ? queue.manual_cursor() : load_field(c, frame.manual_cursor, 1);
    gsp_sub(c, r[A14], frame.main_top, 0);
    if (r[A14] <= frame.main_top) {
        native::hit(manual_full);
        return;
    }
    native::hit(manual_append);
    r[A0] = xy(0x100, 0x100);
    r[A5] = gsp_rl(c, r[A5], 16);
    const auto distance = frame.manual_end - r[A14];
    if (native_cursor && distance % DrawCommand::bits == 0 &&
        distance < DrawQueue::manual_capacity * DrawCommand::bits) {
        queue.manual_command(distance / DrawCommand::bits) = {r[A5], r[A4], r[A3], r[A2], r[A1], r[A0]};
        r[A14] -= DrawCommand::bits;
        queue.set_manual_cursor(r[A14]);
    } else {
        for (unsigned reg = A0; reg <= A5; ++reg) {
            r[A14] -= 32;
            wr_long(c, r[A14], r[reg]);
        }
        store_field(c, frame.manual_cursor, 1, r[A14]);
    }
    r[A5] = gsp_rl(c, r[A5], 16);
}

namespace {
bool copy_manual_queue(gsp_t *c)
{
    auto &r = c->r;
    auto &board = *machine::machine_of(c);
    auto &queue = board.draws;
    r[A2] = c->draw_ram_base ? queue.manual_cursor() : rd_long(c, frame.manual_cursor);
    r[A1] = frame.manual_end;
    gsp_sub(c, r[A2], r[A1], 0);
    if (r[A2] >= r[A1]) return true;
    native::hit(manual);
    if (c->draw_ram_base) queue.set_manual_cursor(r[A1]);
    else wr_long(c, frame.manual_cursor, r[A1]);
    r[A5] = r[B0 + 2];
    if (c->draw_ram_base && c->fs[1] == 32 && r[A2] >= frame.main_top &&
        (r[A1] - r[A2]) % DrawCommand::bits == 0) {
        for (unsigned i = 0; r[A1] > r[A2]; ++i) {
            auto command = queue.manual_command(i);
            r[A1] -= DrawCommand::bits;
            r[A0] = gsp_addxy(c, command.get(DrawCommand::position), r[A5]);
            command.set(DrawCommand::position, r[A0]);
            append_display_command(c, command);
            // The manual queue draws the screen's flat panels (flash, fade, wipes); the wide picture needs them too.
            if (board.wide_draw)
                board.wide_draw(board.user, machine::WideCommand{command, 0, false, true});
            gsp_sub(c, r[A1], r[A2], 0);
        }
    } else {
        do {
            for (unsigned pair = 0; pair < DrawCommand::pairs; ++pair) {
                r[A1] -= c->fs[1];
                auto value = load_field(c, r[A1], 1);
                if (pair == 3) {
                    r[A0] = gsp_addxy(c, value, r[A5]);
                    value = r[A0];
                }
                r[A4] -= c->fs[1];
                store_field(c, r[A4], 1, value);
            }
            ++r[B0 + 13];
            gsp_sub(c, r[A1], r[A2], 0);
        } while (r[A1] > r[A2]);
    }
    r[B0] = rd_word(c, r[B0 + 11]);
    const auto remaining_status = static_cast<int32_t>(r[B0]) < 0 ? r[B0] : r[B0 + 13];
    GSP_NZ(c, remaining_status);
    c->v = 0;
    if (static_cast<int32_t>(remaining_status) < 0) return true;
    native::hit(manual_start);
    r[A1] = 1;
    write_raw(c, eq::gsp::INTENB + 1, 1, 1);
    c->fs[0] = 16;
    c->fe[0] = 1;
    return start_dma_interrupt(c, frame.after_manual);
}

} // namespace

bool draw_display_frame(gsp_t *c)
{
    auto &r = c->r;
    native::hit(frame_draw);
    r[A0] = rd_word(c, frame.on);
    GSP_NZ(c, r[A0]);
    c->v = 0;
    if (!r[A0]) { native::hit(display_off); return true; }

    r[A1] = rd_word(c, frame.special);
    const bool special_screen = r[A1] != 0;
    bool second_page = special_screen;
    if (second_page) native::hit(special_page);
    else {
        r[A1] = read_frame_word(c, FrameWord::page);
        second_page = r[A1] == 0;
        if (second_page) native::hit(page_one);
    }
    const DisplayPage page{D::SCRNXP, second_page ? D::PAGE1YO : 0u};
    r[B0 + 2] = xy(page.x, page.y);
    wr_long(c, frame.page_addr, r[B0 + 2]);
    r[A4] = frame.main_top;
    r[B0 + 11] = eq::sys::DMACTRL;
    auto &board = *machine::machine_of(c);
    // The wide picture's list for this page starts here: the shown page is the one drawn next (dirq.cpp shows it
    // before the frame draws), so the list is complete when the frame is over.
    board.wide_page = second_page ? 1 : 0;
    auto &before_bars = board.wide_before_bars[board.wide_page];
    if (board.wide_begin) {
        before_bars.clear();
        board.wide_begin(board.user, board.wide_page, describe_wide_page(c, special_screen));
    }
    if (board.direct_video) {
        native::hit(native_output);
        stop_display_commands(board);
        prepare_display_window(board, static_cast<uint16_t>(page.y), static_cast<uint16_t>(page.y + 253));
    } else {
        wr_word(c, eq::sys::DMACTRL, 0);
        wr_word(c, eq::sys::DMACTRL, 0);
        wr_word(c, eq::sys::DMACONF, 32);
        wr_long(c, eq::sys::DMAWINDOW, xy(page.y, page.y + 253));
    }
    r[B0 + 12] = eq::sys::DMAREGS;
    r[B0 + 13] = UINT32_MAX;
    r[B0 + 14] = r[A4];
    if (c->draw_ram_base) {
        auto &queue = board.draws;
        queue.next = queue.submitted = 0;
        queue.active = true;
    }
    r[B0 + 3] = rd_long(c, frame.world_x) >> 16;
    r[B0 + 4] = xy(r[B0 + 3], rd_long(c, frame.world_y) >> 16);
    r[B0] = frame.world;
    wr_long(c, frame.world, r[B0 + 4]);
    r[B0 + 5] = D::OFLAGS;
    r[B0 + 6] = (r[B0 + 4] + 200) << 16;
    r[A14] = gsp_addxy(c, rd_long(c, frame.min_corner), rd_long(c, frame.top_left));
    r[A13] = gsp_addxy(c, rd_long(c, frame.max_corner), rd_long(c, frame.bottom_right));
    r[A0] = frame.background;
    { Frame depth(c); if (!queue_display_list(c, true)) return false; }
    wr_word(c, frame.present, display_queue_count(c));
    r[A0] = frame.objects;
    { Frame depth(c); if (!queue_display_list(c, false)) return false; }

    r[A0] = rd_long(c, frame.which_screen);
    GSP_NZ(c, r[A0]);
    c->v = 0;
    push_word(c, frame.after_screen);
    if (r[A0] == reset.idle_screen) {
        // The default callback only returns. DMA can interrupt it with its return address still on the stack.
        if (!service_display_interrupts(c, reset.idle_screen)) return false;
        set_program_counter(c, pop_word(c));
    } else if (!c->trace && !c->block_profile && (is_screen_scale_overlay(r[A0]) || is_dcs_logo_overlay(r[A0]))) {
        const auto address = r[A0];
        if (!service_display_interrupts(c, address)) return false;
        set_program_counter(c, address);
        if (is_screen_scale_overlay(address)) draw_screen_scale(c, address, page.y);
        else draw_dcs_logo(c, address, page);
        set_program_counter(c, pop_word(c));
    } else if (const auto draw = find_display_overlay(r[A0]); draw && !c->trace && !c->block_profile) {
        const auto address = r[A0];
        if (!service_display_interrupts(c, address)) return false;
        if (board.wide_begin && (address == frame.horizontal_lines || address == frame.vertical_lines)) {
            const auto &bitmap = board.screen.bitmap;
            before_bars.resize(video::kScreenW * video::kScreenH);
            for (int y = 0; y < video::kScreenH; ++y)
                std::copy_n(bitmap.px + (page.y + y) * bitmap.w + video::kScreenX, video::kScreenW,
                            before_bars.data() + y * video::kScreenW);
        }
        set_program_counter(c, address);
        if (!draw(c, page)) return false;
        set_program_counter(c, pop_word(c));
    } else if (!run_until(c, r[A0], frame.after_screen)) return false;
    if (!copy_manual_queue(c)) return false;
    r[A0] = rd_word(c, frame.halt);
    GSP_NZ(c, r[A0]);
    c->v = 0;
    if (r[A0]) native::hit(halted);
    else {
        r[A0] = frame.objects;
        advance_positions(c);
    }
    return true;
}

// WRESTLE2.ASM enqueues a solid rectangle over the whole game screen.
void bind_manual_draw_queue(const Symbols &s)
{
    frame.main_top = s("DMAQ");
    frame.manual_cursor = s("DMAQCUR");
}

void flash_wrestling_screen(gsp_t *c, FlashColor color)
{
    c->r[A1] = color == FlashColor::red ? 0x1b1b0000u : 0x11110000u;
    c->r[A2] = xy(400, 256);
    c->r[A3] = c->r[A4] = 0;
    c->r[A5] = eq::sys::DMACAL;
    queue_unscaled_draw(c);
}

void clear_display_objects(gsp_t *c)
{
    native::hit(clear_slots);
    c->r[A0] = 0;
    for (auto address : {frame.world_x, frame.world_y, frame.world, reset.scroll_x, reset.scroll_y})
        wr_long(c, address, 0);
    set_object_link(c, frame.background, 0);
    set_object_link(c, frame.objects, 0);
    wr_long(c, reset.callback, 0);
    wr_long(c, frame.min_corner, D::SCRNST);
    wr_long(c, frame.max_corner, D::SCRNEND);
    if (c->draw_ram_base) machine::machine_of(c)->draws.set_manual_cursor(frame.manual_end);
    else wr_long(c, frame.manual_cursor, frame.manual_end);
    set_object_link(c, reset.free, reset.first);
    c->r[A1] = reset.first;
    for (c->r[B0] = D::NOBJ; c->r[B0]; --c->r[B0]) {
        c->r[A14] = c->r[A1];
        c->r[A1] = gsp_add(c, c->r[A1], D::OBSIZ, 0);
        set_object_link(c, c->r[A14], c->r[A1]);
    }
    set_object_link(c, c->r[A14], 0);
}

bool set_game_display_blank(gsp_t *c, bool blank)
{
    auto &machine = *machine::machine_of(c);
    // The polling original is a synchronous call only where translated modules can run it; the standalone
    // game presents one completed image per tick, so it takes the same final write directly (below). Otherwise
    // the board routine would poll VCOUNT to EOSINT inside a call whose budget is not the frame's.
    if (translated_modules() && (machine.process_frame.phase == ProcessFrame::disabled || c->trace ||
                                 c->block_profile || c->fs[0] != 16 || gsp_irq_ready(c)))
        return call(c, symbol(machine, blank ? "display_blank" : "display_unblank"));

    // Free play presents one completed image per game tick. The board routine polls
    // VCOUNT to EOSINT with interrupts masked; only its final blanking write is visible.
    set_status(c, status(c) & ~GSP_ST_IE);
    constexpr uint32_t start_of_horizontal_blank = 0xc0000020u; // HSBLNK
    const auto start = c->io[(start_of_horizontal_blank - machine::kGspIoBase) >> 4];
    c->r[A0] = blank ? (c->fe[0] ? gsp_sext(start, 16) : start) : D::HEBLNKINIT;
    c->c = 0;
    set_result_flags(c, c->r[A0]);
    c->io[(eq::gsp::HEBLNK - machine::kGspIoBase) >> 4] = static_cast<uint16_t>(c->r[A0]);
    set_status(c, status(c) | GSP_ST_IE);
    return true;
}

void initialize_game_display(gsp_t *c, DisplayPixels pixels)
{
    const auto saved_status = status(c);
    set_status(c, saved_status & ~GSP_ST_IE);
    c->io[0x11] = GSP_INT_DI | GSP_INT_X2;
    reset_display_output(c, pixels == DisplayPixels::clear);
    discard_display_queue(c);

    wr_long(c, frame.which_screen, reset.idle_screen);
    wr_long(c, frame.top_left, 0);
    wr_long(c, frame.bottom_right, 0);
    wr_word(c, frame.special, 0);
    clear_display_objects(c);
    set_status(c, saved_status);
}

void clear_background_bits(gsp_t *c, uint32_t bits)
{
    native::hit(clear_bits);
    c->r[A0] = 0;
    c->r[A1] = bits;
    GSP_NZ(c, bits);
    c->v = 0;
    for (c->r[A2] = 10000 / 16; c->r[A2]; --c->r[A2]) {
        store_field(c, c->r[A1], 0, 0);
        c->r[A1] += c->fs[0];
    }
}

void disable_page_flip(gsp_t *c)
{
    native::hit(flip_off);
    write_frame_word(c, FrameWord::flip_mode, 0);
    write_frame_word(c, FrameWord::page, UINT32_MAX);
    c->r[A0] = 0u - 4;
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    show_display_page(c, static_cast<uint16_t>(c->r[A0]), false);
}

bool bind_display_dma(const Symbols &s)
{
    dma_irq = s("dma_irq");
    object_trap_return = s("__blk199#dmaok");
    background_trap_return = s("__blk205#dmaok");
    frame = {s("DISPLAYON"), s("special_screen"), s("page_addr"), s("DMAQ"),
             s("DMAQCUR"), s("DMAQ") + D::NOBJ * D::BQCELL, s("WORLDTLX"), s("WORLDTLY"), s("WORLDTL"),
             s("SCRNTL"), s("SCRNLR"), s("TOP_LEFT"), s("BOT_RIGHT"), s("BAKLST"), s("OBJLST"), s("present_pos"),
             s("WHICH_SCREEN"), s("__blk210#doff"), s("__blk210#noman"), s("HALT"), s("GAMSTATE"),
             s("LINE_1"), s("LINE_START"), s("LINES"), s("LINES_VERT")};
    reset = {s("SCROLLX"), s("SCROLLY"), s("dcode_p"), s("OBJSTR"), s("OFREE"), s("BAKBITS"), s("DUMRETS")};
    if (frame.manual_end != s("gndstat")) { s.error = "unexpected size of the manual DMA queue"; return false; }
    return s.error.empty();
}

bool register_display_dma(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    if (!bind_display_dma(s)) return false;
    const auto display = s("DISPLAY"), motion = s("vel_add"), disable_flip = s("dpageflip_off");
    const auto objects = s("dma_objlst2d"), background = s("dma_background");
    const auto enqueue = s("QDMAN"), red = s("flash_red"), white = s("flash_white");
    const auto clear = s("clear_objs"), zero = s("ZERO_BITS");
    if (!error.empty()) return false;
    if (!register_native(enqueue, 1, [](gsp_t *c) { queue_unscaled_draw(c); return returns(c); }, "QDMAN") ||
        !register_native_entry(red, [](gsp_t *c) { flash_wrestling_screen(c, FlashColor::red); return returns(c); }, "flash_red") ||
        !register_native_entry(white, [](gsp_t *c) { flash_wrestling_screen(c, FlashColor::white); return returns(c); }, "flash_white") ||
        !register_native(clear, 1, [](gsp_t *c) { clear_display_objects(c); return returns(c); }, "clear_objs") ||
        !register_native(zero, 1, [](gsp_t *c) { clear_background_bits(c, reset.bits); return returns(c); }, "ZERO_BITS") ||
        !register_native(display, 1, [](gsp_t *c) { return draw_display_frame(c) ? returns(c) : 1; }, "DISPLAY") ||
        !register_native(motion, 1, [](gsp_t *c) { advance_positions(c); return returns(c); }, "vel_add") ||
        !register_native(disable_flip, 1, [](gsp_t *c) { disable_page_flip(c); return returns(c); }, "dpageflip_off") ||
        !register_native_entry(dma_irq, consume_entry, "dma_irq") ||
        !register_native(objects, 1, [](gsp_t *c) { return queue_display_list(c, false) ? returns(c) : 1; }, "dma_objlst2d") ||
        !register_native(background, 1, [](gsp_t *c) { return queue_display_list(c, true) ? returns(c) : 1; }, "dma_background")) {
        error = "cannot register display DMA";
        return false;
    }
    return true;
}
} // namespace wwf::game

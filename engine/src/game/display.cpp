// DISPLAY.ASM: the DMA interrupt consumes one display command and returns to the interrupted code.
#include "game/display.h"
#include "game/objects.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>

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
    m.submit_draw(command);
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
        const auto value = gsp_ld(c, cursor, 1);
        destination -= c->fs[1];
        gsp_st(c, destination, 1, value);
    }
    destination += DrawCommand::bits;
    if (static_cast<int32_t>(--remaining) < 0) {
        native::hit(empty);
        gsp_wr(c, eq::gsp::INTENB + 1, 1, destination & 1u);
        remaining = UINT32_MAX;
    } else {
        native::hit(next_entry);
    }
}

int consume_entry(gsp_t *c)
{
    consume_dma(c);
    gsp_set_st(c, gsp_pop(c));
    c->pc = gsp_pop(c);
    return 1;
}
} // namespace

namespace {
namespace D = eq::display;
uint32_t xy(uint32_t x, uint32_t y) { return (x & 0xffffu) | (y << 16); }
int x_coord(uint32_t v) { return static_cast<int16_t>(v); }
int y_coord(uint32_t v) { return static_cast<int16_t>(v >> 16); }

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

bool enqueue_sprite(gsp_t *c, uint32_t trap_return)
{
    auto &r = c->r;
    const auto previous = append_display_command(c, {r[A12], r[A11], r[A10], r[A9], r[A8], r[A5]});
    const auto remaining = gsp_add(c, previous, 1, 0);
    if (!c->z && !(c->n ^ c->v)) { native::hit(p_ol_busy); return true; }
    c->st_rest &= ~GSP_ST_IE;
    r[A1] = 1;
    gsp_wr(c, eq::gsp::INTENB + 1, 1, 1);
    c->fs[0] = 16;
    c->fe[0] = 1;
    r[B0] = rd_word(c, r[B0 + 11]);
    const auto status = static_cast<int32_t>(r[B0]) < 0 ? r[B0] : remaining;
    GSP_NZ(c, status);
    c->v = 0;
    if (!c->n) {
        native::hit(p_ol_start);
        if (!start_dma_interrupt(c, trap_return)) return false;
    }
    c->st_rest |= GSP_ST_IE;
    return true;
}
} // namespace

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
            c->pc = return_pc;
            native::hit(direct_dma_irq);
            return true;
        }
    }
    const auto cursor = c->r[B0 + 14], sp = c->r[SP];
    if (machine::machine_of(c)->process_frame.phase == ProcessFrame::disabled ||
        c->trace || c->block_profile || c->fs[1] != 32 || c->r[B0 + 12] != eq::sys::DMAREGS ||
        (sp & 31) || sp < machine::kRamBase + 64 || sp > machine::kRamEnd ||
        cursor < machine::kRamBase + DrawCommand::bits || cursor > machine::kRamEnd ||
        (cursor > sp - 64 && cursor - DrawCommand::bits < sp) ||
        gsp_trap_target(c, 1) != dma_irq) return false;
    const auto *entry = gsp_native_find_entry(dma_irq);
    if (!entry || entry->fn != consume_entry) return false;
    const auto status = gsp_get_st(c);
    c->pc = dma_irq;
    c->st_rest &= ~(GSP_ST_IE | GSP_ST_PBX);
    c->r[SP] -= 64;
    consume_dma(c);
    c->r[SP] = sp;
    gsp_set_st(c, status);
    c->pc = return_pc;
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
    return !c->stop && gsp_service_interrupt(c, return_pc) != 0;
}

bool start_dma_interrupt(gsp_t *c, uint32_t return_pc)
{
    if (deliver_dma(c, return_pc)) return true;
    gsp_trap(c, 1, return_pc);
    if (c->pc != dma_irq) return false;
    consume_entry(c);
    return c->pc == return_pc;
}

namespace {
struct {
    uint32_t on, special, page, flip, page_addr, main_top, manual_cursor, manual_end;
    uint32_t world_x, world_y, world, min_corner, max_corner, top_left, bottom_right;
    uint32_t background, objects, present, which_screen, after_screen, after_manual, halt;
} frame;
struct { uint32_t scroll_x, scroll_y, callback, first, free, bits, idle_screen; } reset;
native::Probe manual_full("QDMAN: manual queue full"), manual_append("QDMAN: unscaled command queued");
native::Probe clear_slots("clear_objs: initialize object pool"), clear_bits("ZERO_BITS: clear background bitmap");
native::Probe frame_draw("DISPLAY"), display_off("DISPLAY: display off"), special_page("DISPLAY: special screen (page 1)"),
    page_one("DISPLAY: page 1"), manual("DISPLAY: manual DMA queue copied"), manual_start("DISPLAY: manual DMA: trap 1"),
    halted("DISPLAY: halted: no velocities"), velocity("vel_add: an object"), flip_off("dpageflip_off: page 0 shown");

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
                gsp_st(c, r[A1], 1, r[reg]);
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
    r[A14] = native_cursor ? queue.manual_cursor() : gsp_ld(c, frame.manual_cursor, 1);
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
        gsp_st(c, frame.manual_cursor, 1, r[A14]);
    }
    r[A5] = gsp_rl(c, r[A5], 16);
}

namespace {
bool copy_manual_queue(gsp_t *c)
{
    auto &r = c->r;
    auto &queue = machine::machine_of(c)->draws;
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
            gsp_sub(c, r[A1], r[A2], 0);
        }
    } else {
        do {
            for (unsigned pair = 0; pair < DrawCommand::pairs; ++pair) {
                r[A1] -= c->fs[1];
                auto value = gsp_ld(c, r[A1], 1);
                if (pair == 3) {
                    r[A0] = gsp_addxy(c, value, r[A5]);
                    value = r[A0];
                }
                r[A4] -= c->fs[1];
                gsp_st(c, r[A4], 1, value);
            }
            ++r[B0 + 13];
            gsp_sub(c, r[A1], r[A2], 0);
        } while (r[A1] > r[A2]);
    }
    r[B0] = rd_word(c, r[B0 + 11]);
    const auto status = static_cast<int32_t>(r[B0]) < 0 ? r[B0] : r[B0 + 13];
    GSP_NZ(c, status);
    c->v = 0;
    if (c->n) return true;
    native::hit(manual_start);
    r[A1] = 1;
    gsp_wr(c, eq::gsp::INTENB + 1, 1, 1);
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
    bool second_page = r[A1] != 0;
    if (second_page) native::hit(special_page);
    else {
        r[A1] = rd_word(c, frame.page);
        second_page = r[A1] == 0;
        if (second_page) native::hit(page_one);
    }
    const DisplayPage page{D::SCRNXP, second_page ? D::PAGE1YO : 0u};
    r[B0 + 2] = xy(page.x, page.y);
    wr_long(c, frame.page_addr, r[B0 + 2]);
    r[A4] = frame.main_top;
    r[B0 + 11] = eq::sys::DMACTRL;
    wr_word(c, eq::sys::DMACTRL, 0);
    wr_word(c, eq::sys::DMACTRL, 0);
    r[B0 + 12] = eq::sys::DMAREGS;
    r[B0 + 13] = UINT32_MAX;
    r[B0 + 14] = r[A4];
    if (c->draw_ram_base) {
        auto &queue = machine::machine_of(c)->draws;
        queue.next = queue.submitted = 0;
        queue.active = true;
    }
    wr_word(c, eq::sys::DMACONF, 32);
    wr_long(c, eq::sys::DMAWINDOW, xy(page.y, page.y + 253));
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
    gsp_push(c, frame.after_screen);
    if (r[A0] == reset.idle_screen) {
        // The default callback only returns. DMA can interrupt it with its return address still on the stack.
        if (!service_display_interrupts(c, reset.idle_screen)) return false;
        c->pc = gsp_pop(c);
    } else if (!c->trace && !c->block_profile && (is_screen_scale_overlay(r[A0]) || is_dcs_logo_overlay(r[A0]))) {
        const auto address = r[A0];
        if (!service_display_interrupts(c, address)) return false;
        c->pc = address;
        if (is_screen_scale_overlay(address)) draw_screen_scale(c, address, page.y);
        else draw_dcs_logo(c, address, page);
        c->pc = gsp_pop(c);
    } else if (const auto draw = find_display_overlay(r[A0]); draw && !c->trace && !c->block_profile) {
        const auto address = r[A0];
        if (!service_display_interrupts(c, address)) return false;
        c->pc = address;
        if (!draw(c, page)) return false;
        c->pc = gsp_pop(c);
    } else if (!gsp_run_until(c, r[A0], frame.after_screen)) return false;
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
    if (machine.process_frame.phase == ProcessFrame::disabled || c->trace || c->block_profile ||
        c->fs[0] != 16 || gsp_irq_ready(c))
        return call(c, machine.symbol(blank ? "display_blank" : "display_unblank"));

    // Free play presents one completed image per game tick. The board routine polls
    // VCOUNT to EOSINT with interrupts masked; only its final blanking write is visible.
    c->st_rest &= ~GSP_ST_IE;
    constexpr uint32_t start_of_horizontal_blank = 0xc0000020u; // HSBLNK
    c->r[A0] = blank ? gsp_ld(c, start_of_horizontal_blank, 0) : D::HEBLNKINIT;
    c->c = 0;
    set_result_flags(c, c->r[A0]);
    gsp_st(c, eq::gsp::HEBLNK, 0, c->r[A0]);
    c->st_rest |= GSP_ST_IE;
    return true;
}

void initialize_game_display(gsp_t *c, DisplayPixels pixels)
{
    namespace S = eq::sys;
    const auto status = gsp_get_st(c);
    c->st_rest &= ~GSP_ST_IE;
    wr_word(c, eq::gsp::INTENB, GSP_INT_DI | GSP_INT_X2);
    wr_word(c, S::DMACTRL, 0);
    wr_word(c, S::DMACTRL, 0);
    wr_word(c, S::CMAPSEL, 0);
    wr_word(c, S::DMATEST, 0);

    // The clip registers hold horizontal limits first, then vertical limits.
    constexpr unsigned width = machine::kBitmapW;
    constexpr unsigned rows = S::SCRNE / (8 * width);
    constexpr unsigned draw_rows = rows - 2;
    wr_word(c, S::DMACONF, 0);
    wr_long(c, S::DMAWINDOW, xy(0, width - 1));
    wr_word(c, S::DMACONF, 0x30);
    wr_long(c, S::DMAWINDOW, xy(0, draw_rows - 1));
    wr_long(c, S::DMASCALEX, xy(0x100, 0x100));
    discard_display_queue(c);

    if (pixels == DisplayPixels::clear) {
        constexpr unsigned erase_start = draw_rows * width * 8;
        for (unsigned addr = 0; addr < erase_start; addr += 32) wr_long(c, addr, 0);
        for (unsigned addr = erase_start; addr < S::SCRNE; addr += 16) wr_word(c, addr, S::ERASECOL);
    }
    wr_long(c, frame.which_screen, reset.idle_screen);
    wr_long(c, frame.top_left, 0);
    wr_long(c, frame.bottom_right, 0);
    wr_word(c, frame.special, 0);
    clear_display_objects(c);
    gsp_set_st(c, status);
}

void clear_background_bits(gsp_t *c, uint32_t bits)
{
    native::hit(clear_bits);
    c->r[A0] = 0;
    c->r[A1] = bits;
    GSP_NZ(c, bits);
    c->v = 0;
    for (c->r[A2] = 10000 / 16; c->r[A2]; --c->r[A2]) {
        gsp_st(c, c->r[A1], 0, 0);
        c->r[A1] += c->fs[0];
    }
}

void disable_page_flip(gsp_t *c, uint32_t flip, uint32_t page)
{
    native::hit(flip_off);
    wr_word(c, flip, 0);
    wr_word(c, page, UINT32_MAX);
    c->r[A0] = 0u - 4;
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    wr_word(c, eq::gsp::DPYSTRT, c->r[A0]);
    if (auto *screen = native::screen()) screen->show(static_cast<uint16_t>(c->r[A0]));
}

bool bind_display_dma(const Symbols &s)
{
    dma_irq = s("dma_irq");
    object_trap_return = s("__blk199#dmaok");
    background_trap_return = s("__blk205#dmaok");
    frame = {s("DISPLAYON"), s("special_screen"), s("dpage"), s("dpageflip"), s("page_addr"), s("DMAQ"),
             s("DMAQCUR"), s("DMAQ") + D::NOBJ * D::BQCELL, s("WORLDTLX"), s("WORLDTLY"), s("WORLDTL"),
             s("SCRNTL"), s("SCRNLR"), s("TOP_LEFT"), s("BOT_RIGHT"), s("BAKLST"), s("OBJLST"), s("present_pos"),
             s("WHICH_SCREEN"), s("__blk210#doff"), s("__blk210#noman"), s("HALT")};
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
    if (!gsp_native_register(enqueue, 1, [](gsp_t *c) { queue_unscaled_draw(c); return returns(c); }, "QDMAN") ||
        !gsp_native_register_entry(red, [](gsp_t *c) { flash_wrestling_screen(c, FlashColor::red); return returns(c); }, "flash_red") ||
        !gsp_native_register_entry(white, [](gsp_t *c) { flash_wrestling_screen(c, FlashColor::white); return returns(c); }, "flash_white") ||
        !gsp_native_register(clear, 1, [](gsp_t *c) { clear_display_objects(c); return returns(c); }, "clear_objs") ||
        !gsp_native_register(zero, 1, [](gsp_t *c) { clear_background_bits(c, reset.bits); return returns(c); }, "ZERO_BITS") ||
        !gsp_native_register(display, 1, [](gsp_t *c) { return draw_display_frame(c) ? returns(c) : 1; }, "DISPLAY") ||
        !gsp_native_register(motion, 1, [](gsp_t *c) { advance_positions(c); return returns(c); }, "vel_add") ||
        !gsp_native_register(disable_flip, 1, [](gsp_t *c) { disable_page_flip(c, frame.flip, frame.page); return returns(c); }, "dpageflip_off") ||
        !gsp_native_register_entry(dma_irq, consume_entry, "dma_irq") ||
        !gsp_native_register(objects, 1, [](gsp_t *c) { return queue_display_list(c, false) ? returns(c) : 1; }, "dma_objlst2d") ||
        !gsp_native_register(background, 1, [](gsp_t *c) { return queue_display_list(c, true) ? returns(c) : 1; }, "dma_background")) {
        error = "cannot register display DMA";
        return false;
    }
    return true;
}
} // namespace wwf::game

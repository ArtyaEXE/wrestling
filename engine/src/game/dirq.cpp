// MAIN.ASM: frame interrupt and the cabinet switch samples taken at its start.
#include "game/dirq.h"
#include "game/display.h"
#include "game/display_state.h"
#include "game/palette.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"
#include "game/processor_state.h"
#include "game/vector_table.h"
#include "game/vram.h"
#include "game/execution.h"
#include "game/interrupt.h"

namespace wwf::game {
namespace {
uint32_t legacy_frame_address(FrameWord field)
{
    constexpr auto base = machine::kRamBase + GSP_FRAME_TIMING_OFFSET;
    if (field == FrameWord::page) return machine::kRamBase + GSP_DISPLAY_PAGE_BITS;
    if (field == FrameWord::rolling) return base + GSP_ROLLING_FRAME_BITS;
    return base + 16 * static_cast<unsigned>(field);
}
}

uint32_t read_frame_word(gsp_t *c, FrameWord field)
{
    if (!c->frame_timing_base || c->fs[0] != 16) return rd_word(c, legacy_frame_address(field));
    const auto value = machine::machine_of(c)->frame_timing.word(field).get();
    return c->fe[0] ? gsp_sext(value, 16) : value;
}

void write_frame_word(gsp_t *c, FrameWord field, uint32_t value)
{
    if (c->frame_timing_base)
        machine::machine_of(c)->frame_timing.word(field).set(static_cast<uint16_t>(value));
    else wr_word(c, legacy_frame_address(field), value);
}

namespace {
struct {
    uint32_t state, dip, coins, players, secondary, last, older, cursor, bottom;
} switches;
native::Probe new_switch("switch_stack: a switch newly closed"), full_stack("switch_stack: the stack full");
namespace hw = eq::gsp;
namespace D = eq::display;
struct {
    uint32_t dma_wait, switch_entry, after_switch;
    uint32_t clock_phase, seconds, acquire, read_clock, alarm;
    uint32_t raw, current, old, down, up;
    uint32_t counters, fraction, pulses, coin_output, watchdog, bog, restart;
} frame;
native::Probe interrupt("DIRQ"), busy("DIRQ: still drawing"), queue_wait("DIRQ: waiting for the DMA queue"),
    queue_stopped("DIRQ: DMA queue stopped"), flip_page("DIRQ: page flip"), dma_stopped("DIRQ: DMA stopped (flip)"),
    erase("DIRQ: erase"), engine_erase("DIRQ: the hidden page erased by the engine"), draw("DIRQ: draw"),
    clock_tick("DIRQ: clock"), acquire_clock("DIRQ: acquire time"), eighth("DIRQ: every 8th"), coins_tick("DIRQ: coin counters");

bool clock_update(gsp_t *c)
{
    if (!translated_modules()) return true;
    auto &phase = c->r[A2];
    phase = rd_long(c, frame.clock_phase);
    if (static_cast<int32_t>(phase) < 0) return true;
    native::hit(clock_tick);
    phase = gsp_add(c, phase, 1, 0);
    wr_long(c, frame.clock_phase, phase);
    if (phase == 1) {
        // DIAG reads the board clock and MAIN runs its scheduled alarm functions.
        if (!call(c, frame.read_clock)) return false;
        c->r[A2] = rd_word(c, frame.seconds);
        if (!c->r[A2] && !call(c, frame.alarm)) return false;
    } else if (phase == 27) {
        native::hit(acquire_clock);
        phase = 0;
        wr_long(c, frame.clock_phase, phase);
        if (!call(c, frame.acquire)) return false;
    }
    return true;
}

void update_inputs(gsp_t *c)
{
    const auto p1 = native::in_word(c, native::kInSwitch, rd_long(c, switches.players));
    const auto coins = native::in_word(c, native::kInCoins, rd_long(c, switches.coins));
    wr_long(c, frame.raw, ~((coins << 16) | (p1 & 0xffffu)));
    const auto p2 = native::in_word(c, native::kInSwitch2, rd_long(c, switches.secondary));
    const auto dip = native::in_word(c, native::kInDip, rd_long(c, switches.dip));
    wr_long(c, frame.raw + 32, ~((dip << 16) | (p2 & 0xffffu)));
    for (uint32_t offset : {0u, 32u}) {
        const auto old = rd_long(c, frame.current + offset);
        const auto now = rd_long(c, frame.raw + offset);
        wr_long(c, frame.old + offset, old);
        wr_long(c, frame.current + offset, now);
        wr_long(c, frame.down + offset, now & ~old);
        wr_long(c, frame.up + offset, old & ~now);
    }
}

void update_coin_pulses(gsp_t *c)
{
    if (!rd_long(c, frame.pulses)) return;
    native::hit(coins_tick);
    unsigned output = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const auto address = frame.pulses + i * 8;
        const auto queued = read_raw(c, address, 8);
        auto duration = read_raw(c, address + 16, 8);
        if (queued && !duration) {
            duration = 2;
            write_raw(c, address + 16, 8, duration);
            write_raw(c, address, 8, queued - 1);
        }
        if (duration) {
            write_raw(c, address + 16, 8, --duration);
            if (duration) output |= 1u << i;
        }
    }
    wr_word(c, rd_long(c, frame.coin_output), (output | 32u) & 0x21u);
}

bool tick_60hz(gsp_t *c, InterruptState &state)
{
    if (!clock_update(c)) return false;
    update_inputs(c);
    write_frame_word(c, FrameWord::elapsed, read_frame_word(c, FrameWord::elapsed) + 1);
    // MAIN loads each counter as a signed byte but writes a word, overlapping the next counter.
    for (unsigned i = 0; i < 5; ++i) {
        const auto address = frame.counters + i * 8;
        const auto value = gsp_sext(read_raw(c, address, 8), 8);
        c->r[A3] = value ? value - 1 : 0;
        if (value) wr_word(c, address, c->r[A3]);
    }
    c->r[A2] = frame.counters + 5 * 8;
    c->r[A1] = 1;
    set_status(c, status(c) & ~GSP_ST_IE);
    write_raw(c, hw::INTENB + hw::DIP, 1, 1);
    const auto count = read_frame_word(c, FrameWord::interrupt_count) + 1;
    write_frame_word(c, FrameWord::interrupt_count, count);
    if (count & 7u) return true;
    native::hit(eighth);
    c->r[A0] = read_frame_word(c, FrameWord::elapsed);
    gsp_sub(c, c->r[A0], 400, 0);
    if (c->r[A0] >= 400) {
        state.pc = frame.restart;
        return false;
    }
    const auto fraction = rd_word(c, frame.fraction);
    if (fraction) wr_word(c, frame.fraction, (fraction & 255u) - 1);
    update_coin_pulses(c);
    const auto watchdog = rd_long(c, frame.watchdog);
    wr_word(c, watchdog, watchdog);
    wr_word(c, frame.bog, native::in_word(c, native::kInVcount, hw::VCOUNT));
    return true;
}

void show_next_page(gsp_t *c, uint32_t mode)
{
    native::hit(flip_page);
    auto &board = *machine::machine_of(c);
    const auto page = read_frame_word(c, FrameWord::page);
    const auto start = page ? 0u - 4 : 0u - 0x1004;
    const unsigned hidden_y = page ? D::PAGE1YO : 0;
    show_display_page(board, static_cast<uint16_t>(start), true);
    write_frame_word(c, FrameWord::page, ~page);
    set_status(c, status(c) & ~GSP_ST_IE);
    unsigned tries = 26000 / 8;
    while (!board.direct_video && static_cast<int32_t>(rd_word(c, eq::sys::DMACTRL)) < 0 && !c->stop) {
        if (!--tries) {
            native::hit(dma_stopped);
            wr_word(c, eq::sys::DMACTRL, 0);
            break;
        }
    }
    if (static_cast<int32_t>(mode) < 0) return;
    native::hit(erase);
    c->r[B0 + 2] = hidden_y * eq::sys::SCRN_PTCH;
    c->r[B0 + 3] = 2 * eq::sys::SCRN_PTCH;
    c->r[B0 + 7] = (127u << 16) | 1u;
    if (board.direct_video && (c->io[8] & hw::SRT)) {
        native::hit(engine_erase);
        board.screen.erase_rows(hidden_y, 2 * 127);
    } else {
        const auto control = rd_word(c, hw::CONTROL);
        wr_word(c, hw::CONTROL, 12);
        wr_word(c, hw::PSIZE, 16);
        fill_region(c, 0);
        wr_word(c, hw::CONTROL, control);
    }
    c->io[(hw::PSIZE - machine::kGspIoBase) >> 4] = eq::sys::PXSIZE;
}

bool update_video(gsp_t *c, uint32_t saved_mode)
{
    auto &board = *machine::machine_of(c);
    bool can_draw = !read_frame_word(c, FrameWord::drawing);
    if (!can_draw) native::hit(busy);
    const auto initial = can_draw ? display_queue_count(c) : UINT32_MAX;
    if (can_draw) c->r[B0] = initial;
    if (can_draw && static_cast<int32_t>(initial) >= 0 && static_cast<int32_t>(rd_word(c, switches.state)) >= 0) {
        native::hit(queue_wait);
        // Only a DMA interrupt can move the queue pointer while the processor is polling it.
        if (!service_display_interrupts(c, frame.dma_wait)) return false;
        if (display_queue_count(c) == initial) {
            native::hit(queue_stopped);
            if (board.direct_video) stop_display_commands(board);
            else {
                wr_word(c, eq::sys::DMACTRL, 0);
                wr_word(c, eq::sys::DMACTRL, 0);
            }
            discard_display_queue(c);
        }
        can_draw = false;
    }
    can_draw = can_draw && !read_frame_word(c, FrameWord::elapsed);
    if (can_draw) {
        const auto mode = read_frame_word(c, FrameWord::flip_mode);
        if (mode) show_next_page(c, mode);
    }
    c->io[8] = static_cast<uint16_t>(saved_mode);
    if (!can_draw) return true;
    native::hit(draw);
    set_status(c, status(c) | GSP_ST_IE);
    transfer_pending_palettes(c);
    const auto sky = read_frame_word(c, FrameWord::sky);
    board.screen.set_color(0, static_cast<uint16_t>(sky));
    write_frame_word(c, FrameWord::drawing, 1);
    write_raw(c, hw::INTENB + hw::DIP, 1, 1);
    if (!call_cpp<draw_display_frame>(c)) return false;
    set_status(c, status(c) & ~GSP_ST_IE);
    write_frame_word(c, FrameWord::drawing, 0);
    return true;
}
}

void sample_switch_stack(gsp_t *c)
{
    auto &r = c->r;
    auto coin_mask = r[A1]; // In diagnostic mode MAIN keeps the mask supplied by its caller.
    if (static_cast<int32_t>(rd_word(c, switches.state)) >= 0) {
        const auto dip = native::in_word(c, native::kInDip, rd_long(c, switches.dip));
        coin_mask = (dip << 4) | 0xffefu;
    }
    const auto coins = native::in_word(c, native::kInCoins, rd_long(c, switches.coins)) & coin_mask;
    const auto players = native::in_word(c, native::kInSwitch, rd_long(c, switches.players));
    const auto sample = gsp_sll(c, coins, 16) | (players & 0xffffu) | 0x6600ffffu;
    native::in_word(c, native::kInSwitch2, rd_long(c, switches.secondary)); // The board is read even though MAIN discards it.
    const auto last = rd_long(c, switches.last), older = rd_long(c, switches.older);
    wr_long(c, switches.older, last);
    wr_long(c, switches.last, sample);
    r[A0] = sample;
    r[A1] = last;
    auto &edges = r[A2];
    edges = older & last & ~sample;
    GSP_NZ(c, older);
    c->z = edges == 0;
    c->v = 0;
    if (!edges) return;

    native::hit(new_switch);
    auto &cursor = r[A3];
    cursor = rd_long(c, switches.cursor);
    while (edges) {
        if (!gsp_sub(c, cursor, switches.bottom, 0)) {
            native::hit(full_stack);
            return; // A partial batch has written words, but MAIN only publishes a complete batch.
        }
        unsigned bit = 31;
        while (!(edges & (1u << bit))) --bit;
        edges &= ~(1u << bit);
        r[A0] = 31 - bit;
        r[A1] = bit;
        cursor -= c->fs[0];
        store_field(c, cursor, 0, bit);
    }
    c->n = c->v = c->c = 0;
    c->z = 1;
    wr_long(c, switches.cursor, cursor);
}

namespace {
constexpr std::array<int, 24> saved_regs = {
    B0, B0+1, B0+2, B0+3, B0+4, B0+5, B0+6, B0+7, B0+11,
    A0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14
};
native::Probe direct_irq("frame: display interrupt returned directly");
// sp is the interrupt frame's stack pointer at this point (the caller's nested frame), the value MAIN writes
// into the pending/enable registers; state.pc is where a board restart resumes.
bool display_tick(gsp_t *c, InterruptState &state, uint32_t sp)
{
    native::hit(interrupt);
    write_raw(c, hw::INTPEND + hw::DIP, 1, sp);
    write_raw(c, hw::INTENB + hw::DIP, 1, sp);
    set_status(c, status(c) | GSP_ST_IE);
    c->fs[0] = 16;
    c->fe[0] = 1;
    c->r[A1] = read_frame_word(c, FrameWord::rolling) + 1;
    write_frame_word(c, FrameWord::rolling, c->r[A1]);
    c->r[A8] = hw::DPYCTL;
    const auto mode = c->r[A7] = gsp_sext(c->io[8], 16);
    c->io[8] = hw::NIL | hw::DXV | hw::SRT | 16u;
    c->r[A2] = read_raw(c, 510u * eq::sys::SCRN_PTCH, 8); // Restart shift-register transfer at the erase line.
    push_word(c, frame.after_switch);
    if (!service_display_interrupts(c, frame.switch_entry)) return false;
    sample_switch_stack(c);
    pop_word(c);
    return update_video(c, mode) && tick_60hz(c, state);
}
} // namespace

bool display_interrupt_ready(const gsp_t *c)
{
    const unsigned pending = c->io[0x11] & c->io[0x12];
    return (status(c) & GSP_ST_IE) && (pending & GSP_INT_DI) && !(pending & GSP_INT_HI);
}

bool can_deliver_display_tick(const InterruptState &state, gsp_t *c, uint32_t entry)
{
    constexpr auto frame_bits = (saved_regs.size() + 2) * 32;
    const auto sp = state.sp;
    return !c->trace && !c->block_profile && !(sp & 31) && sp >= machine::kRamBase + frame_bits &&
           sp <= machine::kRamEnd && trap_target(c, 10) == entry;
}

bool deliver_display_tick(gsp_t *c, uint32_t entry, InterruptState &state)
{
    const auto pc = state.pc, saved_status = state.status, sp = state.sp;
    for (size_t i = 0; i < saved_regs.size(); ++i) state.regs[i] = c->r[saved_regs[i]];
    // Nested board services still observe the interrupted stack depth: the context is the interrupt frame.
    state.sp = sp - 32u * (2u + static_cast<uint32_t>(state.regs.size()));
    state.pc = entry;
    state.status &= ~(GSP_ST_IE | GSP_ST_PBX);
    apply_interrupt_state(c, state);
    if (!display_tick(c, state, state.sp)) {
        // Restart or a suspended board service takes ownership of the live interrupt.
        // Materialize only its reserved slots, leaving nested frames and their SP intact.
        const auto after = state.pc;
        const auto live = interrupt_state(c);
        uint32_t slot = sp;
        wr_long(c, slot -= 32, pc);
        wr_long(c, slot -= 32, saved_status);
        for (auto value : state.regs) wr_long(c, slot -= 32, value);
        state = live;
        if (after != entry) state.pc = after;  // the clock's restart replaced the continuation
        apply_interrupt_state(c, state);
        return false;
    }
    for (size_t i = 0; i < saved_regs.size(); ++i) c->r[saved_regs[i]] = state.regs[i];
    state.sp = sp;
    state.status = saved_status;
    state.pc = pc;
    apply_interrupt_state(c, state);
    native::hit(direct_irq);
    return true;
}

bool handle_frame_interrupt(gsp_t *c, InterruptState &state)
{
    const auto interrupted_pc = state.pc;
    for (auto reg : saved_regs) push_word(c, c->r[reg]);
    if (!display_tick(c, state, interrupt_state(c).sp)) {
        const auto after = state.pc;
        const auto live = interrupt_state(c);
        state = live;
        if (after != interrupted_pc) state.pc = after;
        apply_interrupt_state(c, state);
        return false;
    }
    for (auto i = saved_regs.rbegin(); i != saved_regs.rend(); ++i) c->r[*i] = pop_word(c);
    state.status = pop_word(c);
    state.pc = pop_word(c);
    apply_interrupt_state(c, state);
    return true;
}

int frame_interrupt(gsp_t *c)
{
    // The trap that entered DIRQ pushed the interrupted return address and status: the record the handler
    // works on is the state before those two words, so that its pops leave the stack where it started.
    auto state = interrupt_state(c);
    state.pc = rd_long(c, state.sp + 32);
    state.sp += 64;
    handle_frame_interrupt(c, state);
    return 1;
}

bool register_frame_interrupt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_queue(s);
    if (!bind_display_dma(s)) return false;
    switches = {s("GAMSTATE"), s("_dipswitch_addr"), s("_coin_addr"), s("_switch_addr"), s("_switch2_addr"),
                s("swtemp1"), s("swtemp2"), s("swstack_p"), s("swstackbot")};
    frame = {s("__blk44#dqwait"), s("switch_stack"), s("MAIN::DIRQ.after_switch_stack"),
             s("_clk_rd"), s("_tseconds"), s("_aquire_time"), s("_get_time"),
             s("_AlarmClock"), s("FSWITCH"), s("switches_cur"), s("switches_old"), s("switches_down"), s("switches_up"),
             s("C_FLAGS"), s("C_FRAC"), s("COINCNTR"), s("_coin_counter_addr"), s("_watchdog_addr"), s("dma_bog"), s("init_prog")};
    const auto irq = s("DIRQ");
    const auto sample = s("switch_stack");
    if (!error.empty()) return false;
    if (!register_native(irq, 1, frame_interrupt, "DIRQ") ||
        !register_native(sample, 1, [](gsp_t *c) { sample_switch_stack(c); return returns(c); }, "switch_stack")) {
        error = "cannot register the display interrupt";
        return false;
    }
    return true;
}
} // namespace wwf::game

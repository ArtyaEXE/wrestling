// The board's registers and its sound port, as the game reaches them (milestone 5). Moved out of the
// machine's Machine::read16 / write16: the reference keeps its own copies for the CPU's gsp_read /
// gsp_write, the game's device path and its frame cycle use these, and the paired traces compare the
// results. The I/O addresses by VMUX mode are the board's (orig SYS.EQU, WWFSEC.EQU).
#include "game/board.h"

#include "game/ram_access.h"
#include "game/state_access.h"
#include "machine/machine.h"

#include <cstring>
#include <iterator>

namespace wwf::game {

namespace {

constexpr uint16_t kPalEnb = 0x0800;  // SYSCTRL: 1 = the CPU reaches the pixel plane, 0 = the palette plane

// The I/O addresses by VMUX mode (orig SYS.EQU, WWFSEC.EQU): coins, switches, switches 2, watchdog, dip switches,
// sound status, coin counters (and the sound board's reset).
struct IoMap {
    uint32_t coins, sw, sw2, watchdog, dip, soundirq, coinctr;
};
constexpr IoMap kIoMaps[5] = {
    {0x01860030, 0x01860000, 0x01860010, 0x01860030, 0x01860020, 0x01860040, 0x01860010},
    {0x01860090, 0x01860040, 0x01860080, 0x01860090, 0x01860010, 0x01860020, 0x01860080},
    {0x01860060, 0x01860080, 0x01860020, 0x01860060, 0x01860040, 0x01860010, 0x01860020},
    {0x018600a0, 0x01860010, 0x01860080, 0x018600a0, 0x01860020, 0x01860050, 0x01860080},
    {0x01860070, 0x01860020, 0x01860040, 0x01860070, 0x01860010, 0x01860080, 0x01860040},
};

const IoMap &io_map(const machine::Machine &m) { return kIoMaps[m.vmux < 5 ? m.vmux : 0]; }

void reset_sound_line(machine::Machine &m, bool held, bool direct)
{
    if (held != m.sound.reset_held) {
        if (direct)
            m.sound_event(m.user, {held ? audio::SoundEvent::reset_asserted : audio::SoundEvent::reset_released, 0});
        else if (m.sound_byte) m.sound_byte(m.user, held ? -1 : -2);
    }
    m.sound.reset(held);
}

void enable_pic(machine::Machine &m, bool enabled)
{
    if (enabled && !m.pic_running) {
        m.pic_bit12 = 0;
        m.pic_last_cmd = -1;
        m.pic_index = 0;
    }
    m.pic_running = enabled;
}

}  // namespace

uint32_t read_register(machine::Machine &m, uint32_t a)
{
    gsp_t *c = &m.cpu;
    if (a >= machine::kGspIoBase && a < machine::kGspIoEnd) {
        const int i = static_cast<int>((a - machine::kGspIoBase) >> 4);
        // VCOUNT: how far into the frame the CPU is (instructions used), as 289 lines (the game waits for lines on
        // it); HCOUNT: the next value of the noise sequence (next_hcount)
        if (i == 0x1D) return m.vcount();
        if (i == 0x1C) return m.next_hcount();
        return c->io[i];
    }
    if (a >= machine::kDmaBase && a < machine::kDmaEnd) {
        const int i = static_cast<int>((a - machine::kDmaBase) >> 4);
        return i == 1 ? static_cast<uint16_t>(m.dma[1] & 0x7FFF) : m.dma[i];  // never busy: a blit is done at once
    }
    if (a >= machine::kColramBase && a < machine::kColramEnd)
        return m.colram[((a - machine::kColramBase) >> 4) & (machine::kColors - 1)];
    if (a >= machine::kIoBase && a < machine::kIoEnd) {
        const IoMap &io = io_map(m);
        if (a == io.coins) return static_cast<uint16_t>(~m.coin_bits);
        if (a == io.sw) return static_cast<uint16_t>(~(m.player[0] | m.player[1] << 8));
        if (a == io.sw2) return static_cast<uint16_t>(~(m.player[2] | m.player[3] << 8));
        if (a == io.dip) {
            // active low; READ_DIP reverses the bits of each byte: the coinage (DPCOINAGE) is raw bits 14-12
            const uint16_t d = m.skip_selftest ? static_cast<uint16_t>(m.dip & ~0x0002u) : m.dip;
            return m.free_play ? static_cast<uint16_t>(d & ~0x7000u) : d;
        }
        if (a == io.soundirq)  // bit 12: PIC data (0 = there); bit 11: sound board ready; bit 10: 0 = a reply waits
            return static_cast<uint16_t>((m.pic_bit12 ? 1u << 12 : 0) | (1u << 11) |
                                         (m.sound.reply_count > 0 ? 0 : 1u << 10));
        return 0xFFFF;
    }
    if (a == machine::kSound) return m.sound.read_reply();
    if (a == machine::kPic) return m.pic_out;
    if (a == machine::kVmux) return m.vmux;
    if (a == machine::kSysctrl) return m.sysctrl;
    if (a == machine::kCmapsel) return m.cmapsel;
    return 0xFFFF;
}

void write_register(machine::Machine &m, uint32_t a, uint16_t v)
{
    gsp_t *c = &m.cpu;
    if (a >= machine::kGspIoBase && a < machine::kGspIoEnd) {
        const int i = static_cast<int>((a - machine::kGspIoBase) >> 4);
        if (i == 0x12) {  // INTPEND: writing 0 clears DI / WV
            c->io[i] &= static_cast<uint16_t>(~(~v & (GSP_INT_DI | GSP_INT_WV)));
            return;
        }
        c->io[i] = v;
        return;
    }
    if (a >= machine::kDmaBase && a < machine::kDmaEnd) {
        const int i = static_cast<int>((a - machine::kDmaBase) >> 4);
        m.dma[i] = v;
        if (i == 12 || i == 13) {  // the window: left/right, or top/bottom with bit 5 of DMA[15]
            if (m.dma[15] & 0x20) (i == 12 ? m.win_t : m.win_b) = v;
            else (i == 12 ? m.win_l : m.win_r) = v;
        }
        if (i == 1) {  // DMACTRL: the blit, drawn by the engine (it sets the DMA interrupt's pending bit when done)
            if (m.dma_draw) {
                uint16_t regs[12];
                std::memcpy(regs, m.dma, sizeof regs);
                m.dma_draw(m.user, regs);
            } else {
                c->io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
            }
        }
        return;
    }
    if (a >= machine::kColramBase && a < machine::kColramEnd) {
        m.colram[((a - machine::kColramBase) >> 4) & (machine::kColors - 1)] = v & 0x7FFF;
        return;
    }
    if (a >= machine::kIoBase && a < machine::kIoEnd) {
        const IoMap &io = io_map(m);
        if (a == io.coinctr && a != io.watchdog) {
            reset_sound_line(m, (v & 0x10) != 0, false);
            enable_pic(m, (v & 0x20) != 0);
        }
        return;
    }
    if (a == machine::kPic) {
        // bit 4 set: acknowledge (status bit 12 goes high); clear: command v & 15 presents its byte (bit 12 low) -
        // 0 the next serial number byte, 15 an echo
        if (!m.pic_running) return;
        if (v & 0x10) {
            if (m.pic_last_cmd == 0) m.pic_index++;
            else if (v == 0x10) m.pic_index = 0;
            m.pic_bit12 = 1;
            m.pic_last_cmd = -1;
        } else {
            const int cmd = v & 15;
            m.pic_out = cmd == 0 ? m.pic_serial[m.pic_index & 15] : cmd == 15 ? 0x0F : 0;
            m.pic_bit12 = 0;
            m.pic_last_cmd = cmd;
        }
        return;
    }
    if (a == machine::kSound) {
        const auto b = static_cast<uint8_t>(v);
        if (m.sound_byte) m.sound_byte(m.user, b);
        m.sound.write_byte(b);
        return;
    }
    if (a == machine::kVmux) {
        m.vmux = v & 7;
        return;
    }
    if (a == machine::kSysctrl) {
        m.sysctrl = v;
        return;
    }
    if (a == machine::kCmapsel) {
        m.cmapsel = v;
        m.dma[8] = v;
    }
}

bool set_io_map(machine::Machine &m, unsigned mode)
{
    if (mode >= 5) return false;
    const auto &io = kIoMaps[mode];
    const char *names[] = {"_coin_addr", "_switch_addr", "_switch2_addr", "_watchdog_addr", "_dipswitch_addr",
                           "_sound_addr", "_soundirq_addr", "_coin_counter_addr"};
    const uint32_t values[] = {io.coins, io.sw, io.sw2, io.watchdog, io.dip, machine::kSound, io.soundirq, io.coinctr};
    uint32_t slots[std::size(names)];
    for (size_t i = 0; i < std::size(names); ++i) {
        slots[i] = symbol(m, names[i]);
        if (!slots[i]) return false;
    }
    for (size_t i = 0; i < std::size(names); ++i) write_memory(m, slots[i], 32, values[i]);
    m.vmux = static_cast<uint16_t>(mode);
    return true;
}

bool try_reset_sound(machine::Machine &m, uint32_t control)
{
    const IoMap &io = io_map(m);
    if (!m.sound_event || control != io.coinctr || control == io.watchdog) return false;
    reset_sound_line(m, true, true);
    enable_pic(m, true);
    reset_sound_line(m, false, true);
    return true;
}

bool try_send_boot_pulse(machine::Machine &m, uint32_t output, uint8_t byte)
{
    if (!m.sound_event || output != machine::kSound) return false;
    m.sound_event(m.user, {audio::SoundEvent::boot_pulse, byte});
    m.sound.write_boot_pulse(byte);
    return true;
}

bool try_send_sound_command(machine::Machine &m, uint32_t output, uint32_t status, uint16_t command)
{
    const IoMap &io = io_map(m);
    if (!m.sound_event || output != machine::kSound || status != io.soundirq || m.sound.boot_pending ||
        m.sound.reset_held)
        return false;

    // Project the board's final state for legacy status reads and snapshots.
    m.sound.write_command(command);
    m.sound_event(m.user, {audio::SoundEvent::command_word, command});
    return true;
}

}  // namespace wwf::game

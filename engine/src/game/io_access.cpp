// The device paths outside work RAM, moved out of the machine's io_read/io_write. The reference

// keeps its own copy: game/ram_access.cpp calls these, the CPU's gsp_read/gsp_write call the

// machine's, and the paired runs compare the results.

#include "game/io_access.h"



#include "game/board.h"
#include "machine/machine.h"



namespace wwf::game {



namespace {



constexpr uint16_t kPalEnb = 0x0800;  // SYSCTRL: 1 = the CPU reaches the pixel plane, 0 = the palette plane



uint32_t get_bits(const uint8_t *mem, uint32_t bitoff, int bits)

{

    const uint8_t *p = mem + (bitoff >> 3);

    const int shift = static_cast<int>(bitoff & 7);

    const int nbytes = (shift + bits + 7) >> 3;

    uint64_t v = 0;

    for (int i = 0; i < nbytes; i++) v |= static_cast<uint64_t>(p[i]) << (8 * i);

    v >>= shift;

    return bits >= 32 ? static_cast<uint32_t>(v) : static_cast<uint32_t>(v) & ((1u << bits) - 1);

}



void put_bits(uint8_t *mem, uint32_t bitoff, int bits, uint32_t value)

{

    uint8_t *p = mem + (bitoff >> 3);

    const int shift = static_cast<int>(bitoff & 7);

    const int nbytes = (shift + bits + 7) >> 3;

    uint64_t v = 0;

    for (int i = 0; i < nbytes; i++) v |= static_cast<uint64_t>(p[i]) << (8 * i);

    const uint64_t mask = (bits >= 32 ? 0xFFFFFFFFull : ((1ull << bits) - 1)) << shift;

    v = (v & ~mask) | ((static_cast<uint64_t>(value) << shift) & mask);

    for (int i = 0; i < nbytes; i++) p[i] = static_cast<uint8_t>(v >> (8 * i));

}



bool is_mmio(uint32_t a)

{

    return (a >= machine::kPic && a < 0x02000000u) || (a >= machine::kGspIoBase && a < machine::kGspIoEnd);

}



void put_px(machine::Machine &m, int x, int y, uint16_t v)

{

    if (x >= 0 && x < machine::kBitmapW && y >= 0 && y < machine::kBitmapH)

        m.fb[static_cast<size_t>(y) * machine::kBitmapW + x] = v;

}



uint16_t get_px(const machine::Machine &m, int x, int y)

{

    if (x >= 0 && x < machine::kBitmapW && y >= 0 && y < machine::kBitmapH)

        return m.fb[static_cast<size_t>(y) * machine::kBitmapW + x];

    return 0;

}



}  // namespace



uint32_t read_device(machine::Machine &m, uint32_t addr, int bits)

{

    if (addr >= machine::kRomBase) return get_bits(m.rom.data(), addr - machine::kRomBase, bits);

    if (addr >= machine::kCmosBase && addr < machine::kCmosEnd)

        return get_bits(m.cmos.data(), addr - machine::kCmosBase, bits);

    if (addr < machine::kVramEnd) {

        if (m.vram_read) m.vram_read(m.user, program_counter(&m.cpu), addr, bits);

        const bool pal_plane = !(m.sysctrl & kPalEnb);

        uint32_t v = 0;

        for (int i = 0; i < bits; i += 8) {

            const uint32_t pa = addr + static_cast<uint32_t>(i);

            const uint16_t px = get_px(m, static_cast<int>((pa >> 3) & 511), static_cast<int>(pa >> 12));

            v |= static_cast<uint32_t>(pal_plane ? px >> 8 : px & 0xFF) << i;

        }

        return bits >= 32 ? v : v & ((1u << bits) - 1);

    }

    if (addr >= 0x02000000u && addr < 0x02800000u) return 0;  // the image ROM as the CPU sees it: nothing there

    if (is_mmio(addr)) {

        const uint32_t base = addr & ~15u;

        const int shift = static_cast<int>(addr & 15);

        uint32_t v = read_register(m, base);

        if (shift + bits > 16) {

            uint16_t hi = read_register(m, base + 16);

            // WAIT_110 (ATTRACT.ASM, the DCS logo) waits for the DMA with a 32-bit read of DMACTRL: its sign is bit 15

            // of DMASAGL. The DMA is never busy here, so neither half says busy.

            if (base == machine::kDmaBase + 16) hi &= 0x7FFF;

            v |= static_cast<uint32_t>(hi) << 16;

        }

        if (shift + bits > 32) return (v >> shift) | (static_cast<uint32_t>(read_register(m, base + 32)) << (32 - shift));

        v >>= shift;

        return bits >= 32 ? v : v & ((1u << bits) - 1);

    }

    return 0;

}



void write_device(machine::Machine &m, uint32_t addr, int bits, uint32_t value)

{

    if (addr >= machine::kCmosBase && addr < machine::kCmosEnd) {

        put_bits(m.cmos.data(), addr - machine::kCmosBase, bits, value);

        return;

    }

    if (addr < machine::kVramEnd) {

        // the pixel plane: the palette byte comes from the DMA's palette register; the palette plane: the high byte

        const bool pal_plane = !(m.sysctrl & kPalEnb);

        for (int i = 0; i < bits; i += 8) {

            const uint32_t pa = addr + static_cast<uint32_t>(i);

            const int x = static_cast<int>((pa >> 3) & 511), y = static_cast<int>(pa >> 12);

            const uint16_t b = static_cast<uint16_t>((value >> i) & 0xFF);

            if (pal_plane) put_px(m, x, y, static_cast<uint16_t>(b << 8 | (get_px(m, x, y) & 0xFF)));

            else put_px(m, x, y, static_cast<uint16_t>((m.dma[8] & 0xFF) << 8 | b));

        }

        return;

    }

    if (is_mmio(addr)) {

        const uint32_t base = addr & ~15u;

        const int shift = static_cast<int>(addr & 15);

        if (shift == 0 && bits == 16) {

            write_register(m, base, static_cast<uint16_t>(value));

        } else if (shift == 0 && bits == 32) {

            write_register(m, base, static_cast<uint16_t>(value));

            write_register(m, base + 16, static_cast<uint16_t>(value >> 16));

        } else {  // a part of a register (single-bit INTENB / INTPEND updates)

            const uint32_t mask = (bits >= 32 ? 0xFFFFFFFFu : (1u << bits) - 1) << shift;

            uint32_t old = read_register(m, base);

            if (shift + bits > 16) old |= static_cast<uint32_t>(read_register(m, base + 16)) << 16;

            const uint32_t nv = (old & ~mask) | ((value << shift) & mask);

            if (base >= machine::kGspIoBase && ((base - machine::kGspIoBase) >> 4) == 0x12) {  // INTPEND

                const uint16_t clr = static_cast<uint16_t>(mask & ~(value << shift));

                m.cpu.io[0x12] &= static_cast<uint16_t>(~(clr & (GSP_INT_DI | GSP_INT_WV)));

                return;

            }

            write_register(m, base, static_cast<uint16_t>(nv));

            if (shift + bits > 16) write_register(m, base + 16, static_cast<uint16_t>(nv >> 16));

        }

    }

    // ROM and anything unmapped: ignored

}



}  // namespace wwf::game


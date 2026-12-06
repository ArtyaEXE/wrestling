// The six paths of the game's work RAM (game/ram_access.h). Moved from the machine's gsp_read /
// gsp_write; the reference keeps its copies behind the C wrappers, so the frame-by-frame game_hash
// comparison is a differential test of this code against the reference's.
#include "game/ram_access.h"

#include "game/io_access.h"
#include "game/processor_state.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstring>
#include "game/state_access.h"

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

using GameplayAudio = audio::GameplayAudio;
constexpr size_t sound_padding = 4;  // a legacy field can straddle either edge
using SoundWindow = std::array<uint8_t, GameplayAudio::bytes + 2 * sound_padding>;

SoundWindow sound_window(const machine::Machine &m, size_t start)
{
    SoundWindow window;
    const auto bytes = m.gameplay_audio.image(m.cpu.audio_ram_base);
    std::copy_n(m.ram.data() + start - sound_padding, sound_padding, window.begin());
    std::copy(bytes.begin(), bytes.end(), window.begin() + sound_padding);
    std::copy_n(m.ram.data() + start + bytes.size(), sound_padding, window.end() - sound_padding);
    return window;
}

using game::ProcessPool;
using game::ProcessSlot;
using game::ObjectPool;

constexpr size_t list_bytes = ProcessPool::head_bytes + ObjectPool::head_bytes;
using ListWindow = std::array<uint8_t, list_bytes + 4>;

ListWindow list_window(const machine::Machine &m)
{
    ListWindow result;
    std::copy_n(m.ram.data(), result.size(), result.data());
    if (m.cpu.process_ram_base) {
        const auto heads = m.processes.head_image();
        std::copy(heads.begin(), heads.end(), result.data());
    }
    if (m.cpu.object_ram_base)
        std::copy_n(m.objects.head_data(), ObjectPool::head_bytes, result.data() + ProcessPool::head_bytes);
    return result;
}

void restore_list_window(machine::Machine &m, const ListWindow &window)
{
    if (m.cpu.process_ram_base) m.processes.restore_heads(window.data());
    else std::copy_n(window.data(), ProcessPool::head_bytes, m.ram.data());
    const auto object_heads = window.data() + ProcessPool::head_bytes;
    if (m.cpu.object_ram_base) std::copy_n(object_heads, ObjectPool::head_bytes, m.objects.head_data());
    else std::copy_n(object_heads, ObjectPool::head_bytes, m.ram.data() + ProcessPool::head_bytes);
    std::copy_n(window.data() + list_bytes, window.size() - list_bytes, m.ram.data() + list_bytes);
}

bool overlaps_objects(const gsp_t &c, uint32_t addr, int bits)
{
    const auto width = static_cast<uint32_t>(bits - 1);
    return c.object_ram_base && addr + width - c.object_ram_base < GSP_OBJECT_POOL_BITS + width;
}

struct RamRegion {
    uint32_t start = 0, length = 0;
    uint8_t *bytes = nullptr;
    unsigned fighter = ProcessPool::special_count;
};

RamRegion projected_region(machine::Machine &m, uint32_t addr, uint32_t width)
{
    if (const auto timing = m.cpu.frame_timing_base) {
        const auto page = machine::kRamBase + GSP_DISPLAY_PAGE_BITS;
        const auto rolling = timing + GSP_ROLLING_FRAME_BITS;
        if (addr + width - 1 - timing < GSP_FRAME_TIMING_BITS + width - 1)
            return {timing, GSP_FRAME_TIMING_BITS, m.frame_timing.data()};
        if (addr + width - 1 - page < 16 + width - 1)
            return {page, 16, m.frame_timing.page.bytes.data()};
        if (addr + width - 1 - rolling < 16 + width - 1)
            return {rolling, 16, m.frame_timing.rolling.bytes.data()};
    }
    const auto palette = m.cpu.palette_ram_base;
    if (palette && addr + width - 1 - palette < GSP_PALETTE_RAM_BITS + width - 1)
        return {palette, GSP_PALETTE_RAM_BITS, m.palettes.data()};
    const auto roster = m.cpu.roster_ram_base;
    if (roster && addr + width - 1 - roster < GSP_ROSTER_BITS + width - 1)
        return {roster, GSP_ROSTER_BITS, reinterpret_cast<uint8_t *>(m.roster.data())};
    if (const auto base = m.cpu.process_ram_base) {
        const auto offset = addr - base;
        if (offset < GSP_PROCESS_NORMAL_BITS) {
            const auto index = offset / GSP_PROCESS_NORMAL_STRIDE;
            const auto start = base + index * GSP_PROCESS_NORMAL_STRIDE + GSP_PROCESS_TAUNT_WORD_BITS;
            if (addr + width - 1 - start < 32 + width - 1)
                return {start, 32, m.processes.slots[index].round_taunt_word.bytes.data()};
        }
    }
    if (const auto camera = m.cpu.camera_ram_base) {
        if (addr + width - 1 - camera < GSP_CAMERA_POS_BITS + width - 1)
            return {camera, GSP_CAMERA_POS_BITS, reinterpret_cast<uint8_t *>(&m.camera_positions)};
        const auto base = m.cpu.process_ram_base + GSP_PROCESS_NORMAL_BITS;
        const auto offset = addr - base;
        if (offset < GSP_PROCESS_SPECIAL_BITS) {
            const auto slot = offset / GSP_PROCESS_SPECIAL_STRIDE;
            const auto start = base + slot * GSP_PROCESS_SPECIAL_STRIDE + GSP_PROCESS_HEADER_BITS;
            if (addr + width - 1 - start < GSP_FIGHTER_MOTION_BITS + width - 1)
                return {start, GSP_FIGHTER_MOTION_BITS, reinterpret_cast<uint8_t *>(&m.fighter_motions[slot]), slot};
            const auto drone = start - GSP_PROCESS_HEADER_BITS + GSP_DRONE_STATE_OFFSET;
            if (addr + width - 1 - drone < GSP_DRONE_STATE_BITS + width - 1)
                return {drone, GSP_DRONE_STATE_BITS, reinterpret_cast<uint8_t *>(&m.drones[slot])};
        }
    }
    if (!m.cpu.draw_ram_base) return {};
    const auto cursor = m.cpu.draw_cursor_address, queue = m.cpu.draw_ram_base;
    if (addr + width - 1 - cursor < 32 + width - 1)
        return {cursor, 32, m.draws.manual_cursor_image.data()};
    if (addr + width - 1 - queue < GSP_DRAW_QUEUE_BITS + width - 1)
        return {queue, GSP_DRAW_QUEUE_BITS, m.draws.data()};
    return {};
}

struct ObjectEdge {
    static constexpr uint32_t padding = 4;
    std::array<uint8_t, 2 * padding> data;
    size_t boundary;

    ObjectEdge(const machine::Machine &m, bool at_end) : boundary((m.cpu.object_ram_base - machine::kRamBase) / 8)
    {
        if (at_end) {
            boundary += ObjectPool::bytes;
            std::copy_n(m.objects.data() + ObjectPool::bytes - padding, padding, data.data());
            std::copy_n(m.ram.data() + boundary, padding, data.data() + padding);
        } else {
            std::copy_n(m.ram.data() + boundary - padding, padding, data.data());
            std::copy_n(m.objects.data(), padding, data.data() + padding);
        }
    }

    uint32_t offset(uint32_t address) const
    {
        return address - machine::kRamBase - static_cast<uint32_t>((boundary - padding) * 8);
    }

    void restore(machine::Machine &m, bool at_end) const
    {
        if (at_end) {
            std::copy_n(data.data(), padding, m.objects.data() + ObjectPool::bytes - padding);
            std::copy_n(data.data() + padding, padding, m.ram.data() + boundary);
        } else {
            std::copy_n(data.data(), padding, m.ram.data() + boundary - padding);
            std::copy_n(data.data() + padding, padding, m.objects.data());
        }
    }
};

struct ProcessRegion {
    uint32_t address = 0;
    size_t bytes = 0;
    ProcessSlot *slot = nullptr;
};

ProcessRegion process_region(machine::Machine &m, uint32_t addr, int bits)
{
    const auto base = m.cpu.process_ram_base;
    if (!base) return {};
    if (!touches_process_pool(&m.cpu, addr)) return {};
    const auto last = addr + bits - 1;
    auto index = ProcessPool::index_at(std::max(addr, base) - base);
    if (index == ProcessPool::count) return {};
    auto start = base + ProcessPool::offset_of(index);
    if (addr >= start + GSP_PROCESS_HEADER_BITS) {
        if (++index == ProcessPool::count) return {};
        start = base + ProcessPool::offset_of(index);
    }
    if (last < start) return {};
    return {start, ProcessSlot::bytes, &m.processes.slots[index]};
}

// A legacy field can overlap the start of a header or extend into raw PDATA.
// Copy just the header and four bytes on either side for such accesses.
struct ProcessWindow {
    static constexpr uint32_t padding = 4;
    std::array<uint8_t, ProcessSlot::bytes + 2 * padding> data;
    size_t start;

    ProcessWindow(const machine::Machine &m, const ProcessRegion &region) : start((region.address - machine::kRamBase) / 8)
    {
        std::copy_n(m.ram.data() + start - padding, padding, data.begin());
        const auto encoded = region.slot->image();
        std::copy(encoded.begin(), encoded.end(), data.begin() + padding);
        std::copy_n(m.ram.data() + start + region.bytes, padding, data.begin() + padding + region.bytes);
    }

    void write_to(machine::Machine &m, const ProcessRegion &region) const
    {
        region.slot->restore(data.data() + padding);
        std::copy_n(data.begin(), padding, m.ram.data() + start - padding);
        std::copy_n(data.begin() + padding + region.bytes, padding, m.ram.data() + start + region.bytes);
    }
};

}  // namespace

uint32_t read_memory(machine::Machine &m, uint32_t addr, int bits)
{
    gsp_t &c = m.cpu;
    if (addr >= machine::kRamBase && addr < machine::kRamEnd) {
        if ((c.process_ram_base || c.object_ram_base) && addr < machine::kRamBase + GSP_LIST_HEADS_BITS) {
            const auto window = list_window(m);
            return get_bits(window.data(), addr - machine::kRamBase, bits);
        }
        if (const auto region = projected_region(m, addr, bits); region.bytes) {
            if (addr < region.start) {
                const auto low = region.start - addr;
                return read_memory(m, addr, static_cast<int>(low)) |
                    (read_memory(m, region.start, bits - static_cast<int>(low)) << low);
            }
            const auto offset = addr - region.start;
            const auto size = std::min<uint32_t>(bits, region.length - offset);
            const auto low = get_bits(region.bytes, offset, static_cast<int>(size));
            if (size == static_cast<uint32_t>(bits)) return low;
            return low | (read_memory(m, addr + size, bits - static_cast<int>(size)) << size);
        }
        if (overlaps_objects(c, addr, bits)) {
            const auto offset = addr - c.object_ram_base;
            if (offset < GSP_OBJECT_POOL_BITS && offset + bits <= GSP_OBJECT_POOL_BITS)
                return get_bits(m.objects.data(), offset, bits);
            const ObjectEdge edge(m, addr >= c.object_ram_base);
            return get_bits(edge.data.data(), edge.offset(addr), bits);
        }
        if (const auto region = process_region(m, addr, bits); region.bytes) {
            const ProcessWindow window(m, region);
            return get_bits(window.data.data(), addr + ProcessWindow::padding * 8 - region.address, bits);
        }
        if (gsp_overlaps_gameplay_audio(&c, addr, bits)) {
            const auto start = (c.audio_ram_base - machine::kRamBase) / 8;
            const auto window = sound_window(m, start);
            return get_bits(window.data(), addr + sound_padding * 8 - c.audio_ram_base, bits);
        }
        return get_bits(m.ram.data(), addr - machine::kRamBase, bits);
    }
    return read_device(m, addr, bits);
}

void write_memory(machine::Machine &m, uint32_t addr, int bits, uint32_t value)
{
    if (addr == 0x010E7450u && std::getenv("WWF_ZVEL_TRACE"))
        std::fprintf(stderr, "zvel slow %08X pc %08X\n", value, program_counter(&m.cpu));
    gsp_t &c = m.cpu;
    if (addr >= machine::kRamBase && addr < machine::kRamEnd) {
        if ((c.process_ram_base || c.object_ram_base) && addr < machine::kRamBase + GSP_LIST_HEADS_BITS) {
            auto window = list_window(m);
            put_bits(window.data(), addr - machine::kRamBase, bits, value);
            restore_list_window(m, window);
            return;
        }
        if (const auto region = projected_region(m, addr, bits); region.bytes) {
            if (addr < region.start) {
                const auto low = region.start - addr;
                write_memory(m, addr, static_cast<int>(low), value);
                write_memory(m, region.start, bits - static_cast<int>(low), value >> low);
                return;
            }
            const auto offset = addr - region.start;
            const auto size = std::min<uint32_t>(bits, region.length - offset);
            put_bits(region.bytes, offset, static_cast<int>(size), value);
            if (region.fighter < ProcessPool::special_count &&
                offset < static_cast<uint32_t>(eq::plyr::CODE_ADDR - eq::plyr::OBJ_XPOS) + 32 &&
                offset + size > static_cast<uint32_t>(eq::plyr::CODE_ADDR - eq::plyr::OBJ_XPOS))
                restore_fighter_animation_exit(m, region.fighter);
            if (size < static_cast<uint32_t>(bits))
                write_memory(m, addr + size, bits - static_cast<int>(size), value >> size);
            return;
        }
        if (overlaps_objects(c, addr, bits)) {
            const auto offset = addr - c.object_ram_base;
            if (offset < GSP_OBJECT_POOL_BITS && offset + bits <= GSP_OBJECT_POOL_BITS) {
                put_bits(m.objects.data(), offset, bits, value);
            } else {
                const bool at_end = addr >= c.object_ram_base;
                ObjectEdge edge(m, at_end);
                put_bits(edge.data.data(), edge.offset(addr), bits, value);
                edge.restore(m, at_end);
            }
            return;
        }
        if (const auto region = process_region(m, addr, bits); region.bytes) {
            ProcessWindow window(m, region);
            put_bits(window.data.data(), addr + ProcessWindow::padding * 8 - region.address, bits, value);
            window.write_to(m, region);
            return;
        }
        if (gsp_overlaps_gameplay_audio(&c, addr, bits)) {
            const auto start = (c.audio_ram_base - machine::kRamBase) / 8;
            auto window = sound_window(m, start);
            put_bits(window.data(), addr + sound_padding * 8 - c.audio_ram_base, bits, value);
            m.gameplay_audio.restore(c.audio_ram_base, window.data() + sound_padding);
            std::copy_n(window.begin(), sound_padding, m.ram.data() + start - sound_padding);
            std::copy_n(window.end() - sound_padding, sound_padding, m.ram.data() + start + GameplayAudio::bytes);
            return;
        }
        put_bits(m.ram.data(), addr - machine::kRamBase, bits, value);
        return;
    }
    write_device(m, addr, bits, value);
}

}  // namespace wwf::game

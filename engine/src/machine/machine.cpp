#include "machine/machine.h"
#include "xlat/eq.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace wwf::machine {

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
static_assert(GameplayAudio::bytes * 8 == GSP_GAMEPLAY_AUDIO_BITS);
constexpr size_t sound_padding = 4;  // a legacy field can straddle either edge
using SoundWindow = std::array<uint8_t, GameplayAudio::bytes + 2 * sound_padding>;

SoundWindow sound_window(const Machine &m, size_t start)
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
using game::SceneObject;
using game::DrawCommand;
using game::DrawQueue;
using game::PaletteState;
static_assert(ProcessSlot::bytes * 8 == GSP_PROCESS_HEADER_BITS && ProcessPool::head_bytes * 8 == GSP_PROCESS_HEADS_BITS);
static_assert(ProcessPool::normal_bits == GSP_PROCESS_NORMAL_BITS && ProcessPool::special_bits == GSP_PROCESS_SPECIAL_BITS);
static_assert(ProcessPool::normal_count == eq::mproc::NPROC && ProcessPool::special_count == eq::mproc::SNPROC);
static_assert(ProcessPool::normal_stride == eq::mproc::PRCSIZ && ProcessPool::special_stride == eq::mproc::SPRCSIZ);
static_assert((ProcessPool::head_bytes + ObjectPool::head_bytes) * 8 == GSP_LIST_HEADS_BITS);
static_assert(ObjectPool::bytes * 8 == GSP_OBJECT_POOL_BITS);
static_assert(DrawQueue::byte_size * 8 == GSP_DRAW_QUEUE_BITS);
static_assert(game::FrameTiming::bytes * 8 == GSP_FRAME_TIMING_BITS);
static_assert(PaletteState::bytes * 8 == GSP_PALETTE_RAM_BITS);
static_assert(GSP_ROSTER_COUNT == eq::game::NUM_WRES);
using game::FighterMotion;
using game::CameraPositions;
static_assert(sizeof(game::SplitFixedPoint) == 4 && offsetof(game::SplitFixedPoint, whole) == 2);
static_assert(sizeof(game::FighterLong) == 4 && offsetof(game::FighterLong, high) == 2);
static_assert(sizeof(FighterMotion) == FighterMotion::image_bytes && FighterMotion::image_bytes * 8 == GSP_FIGHTER_MOTION_BITS);
static_assert(sizeof(CameraPositions) * 8 == GSP_CAMERA_POS_BITS && CameraPositions::entries == GSP_ROSTER_COUNT + 1);
namespace P = eq::plyr;
static_assert(GSP_PROCESS_HEADER_BITS == P::OBJ_XPOS && P::OBJ_XPOS + GSP_FIGHTER_MOTION_BITS == P::OBJ_BASE);
static_assert(GSP_DRONE_STATE_OFFSET == P::DRN_BUT && sizeof(game::DroneState) * 8 == GSP_DRONE_STATE_BITS);
static_assert(GSP_DRONE_STATE_OFFSET + offsetof(game::DroneState, charged_action) * 8 == P::DRN_BUTCHRG_p);
static_assert(GSP_DRONE_STATE_OFFSET + offsetof(game::DroneState, action) * 8 == P::DRN_ACT_p);
static_assert(GSP_DRONE_STATE_OFFSET + offsetof(game::DroneState, skill_variation) * 8 == P::DRN_SKILLRNDM);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, priority) * 8 == P::OBJ_PRIORITY);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, body) * 8 == P::OBJ_BOXXOFF);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, contact) * 8 == P::OBJ_COLLX1);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, attack) * 8 == P::OBJ_ATTXOFF);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, target_offset) * 8 == P::TGT_XOFF);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, velocity) * 8 == P::OBJ_XVEL);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, gravity) * 8 == P::OBJ_GRAVITY);
static_assert(P::OBJ_XPOS + offsetof(FighterMotion, friction) * 8 == P::OBJ_FRICTION);
constexpr auto links_offset = P::OBJ_XPOS + offsetof(FighterMotion, links) * 8;
static_assert(links_offset + offsetof(game::FighterLinks, nearest) * 8 == P::CLOSEST_DIST);
static_assert(links_offset + offsetof(game::FighterLinks, offset) * 8 == P::ATTACH_XOFF);
static_assert(links_offset + offsetof(game::FighterLinks, partner) * 8 == P::ATTACH_PROC);
static_assert(links_offset + offsetof(game::FighterLinks, image_offset) * 8 == P::ATTACHIMG_XOFF);
static_assert(P::ATTACHIMG_XOFF + 3 * 16 == P::CODE_ADDR);
constexpr auto activity_offset = P::OBJ_XPOS + offsetof(FighterMotion, activity) * 8;
static_assert(activity_offset == P::CODE_ADDR);
constexpr auto continuation_offset = activity_offset - P::OBJ_XPOS;
static_assert(activity_offset + offsetof(game::FighterActivity, allowed_directions) * 8 == P::CAN_MOVE_DIR);
static_assert(activity_offset + offsetof(game::FighterActivity, last_attacker) * 8 == P::WHOHITME);
static_assert(activity_offset + offsetof(game::FighterActivity, pinning_wrestler) * 8 == P::WHOPINNEDME);
static_assert(activity_offset + offsetof(game::FighterActivity, ring_level) * 8 == P::INRING);
static_assert(activity_offset + offsetof(game::FighterActivity, mode) * 8 == P::PLYRMODE);
static_assert(activity_offset + offsetof(game::FighterActivity, dizzy_count) * 8 == P::PLYR_DIZZY_CNT);
constexpr auto animation_offset = P::OBJ_XPOS + offsetof(FighterMotion, animation) * 8;
constexpr auto first_track = animation_offset + offsetof(game::FighterAnimation, tracks) * 8;
using AnimationTrack = game::FighterAnimationTrack;
static_assert(animation_offset == P::PLYR_SHADOW);
static_assert(animation_offset + offsetof(game::FighterAnimation, speed) * 8 == P::ANI_SPEED);
static_assert(first_track + offsetof(AnimationTrack, mode) * 8 == P::ANIMODE);
static_assert(first_track + offsetof(AnimationTrack, script) * 8 == P::ANIBASE);
static_assert(first_track + offsetof(AnimationTrack, cursor) * 8 == P::ANIPC);
static_assert(first_track + offsetof(AnimationTrack, ticks) * 8 == P::ANICNT);
static_assert(first_track + offsetof(AnimationTrack, frame) * 8 == P::CUR_FRAME);
static_assert(first_track + sizeof(AnimationTrack) * 8 == P::ANIMODE2);
static_assert(PaletteState::banks == eq::sys::NUMPAL && PaletteState::capacity == eq::sys::NUMPALT);
static_assert(offsetof(game::PendingPalette, source) * 8 == eq::sys::PALSRC &&
              offsetof(game::PendingPalette, destination) * 8 == eq::sys::PALDEST);
namespace D = eq::display;
static_assert(ObjectPool::count == D::NOBJ && sizeof(SceneObject) * 8 == D::OBSIZ);
static_assert(DrawQueue::manual_capacity == D::NOBJ && DrawCommand::bits == D::BQCELL);
static_assert(offsetof(SceneObject, flags) * 8 == D::OFLAGS && offsetof(SceneObject, control) * 8 == D::OCTRL);
static_assert(offsetof(SceneObject, source) * 8 == D::OSAG && offsetof(SceneObject, size) * 8 == D::OSIZE);
static_assert(offsetof(SceneObject, image) * 8 == D::OIMG && offsetof(SceneObject, owner) * 8 == D::OPLINK);
static_assert(offsetof(SceneObject, scale) * 8 == D::OSCALE && offsetof(SceneObject, draw_x_offset) * 8 == D::ODXOFF);

constexpr size_t list_bytes = ProcessPool::head_bytes + ObjectPool::head_bytes;
using ListWindow = std::array<uint8_t, list_bytes + 4>;

ListWindow list_window(const Machine &m)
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

void restore_list_window(Machine &m, const ListWindow &window)
{
    if (m.cpu.process_ram_base) m.processes.restore_heads(window.data());
    else std::copy_n(window.data(), ProcessPool::head_bytes, m.ram.data());
    const auto object_heads = window.data() + ProcessPool::head_bytes;
    if (m.cpu.object_ram_base) std::copy_n(object_heads, ObjectPool::head_bytes, m.objects.head_data());
    else std::copy_n(object_heads, ObjectPool::head_bytes, m.ram.data() + ProcessPool::head_bytes);
    std::copy_n(window.data() + list_bytes, window.size() - list_bytes, m.ram.data() + list_bytes);
}

bool overlaps_objects(const gsp_t *c, uint32_t addr, int bits)
{
    const auto width = static_cast<uint32_t>(bits - 1);
    return c->object_ram_base && addr + width - c->object_ram_base < GSP_OBJECT_POOL_BITS + width;
}

struct RamRegion {
    uint32_t start = 0, length = 0;
    uint8_t *bytes = nullptr;
    unsigned fighter = ProcessPool::special_count;
};

RamRegion projected_region(Machine &m, uint32_t addr, uint32_t width)
{
    if (const auto timing = m.cpu.frame_timing_base) {
        const auto page = kRamBase + GSP_DISPLAY_PAGE_BITS;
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

    ObjectEdge(const Machine &m, bool at_end) : boundary((m.cpu.object_ram_base - kRamBase) / 8)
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

    uint32_t offset(uint32_t address) const { return address - kRamBase - static_cast<uint32_t>((boundary - padding) * 8); }

    void restore(Machine &m, bool at_end) const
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

ProcessRegion process_region(Machine &m, uint32_t addr, int bits)
{
    const auto base = m.cpu.process_ram_base;
    if (!base) return {};
    if (!gsp_may_touch_process_pool(&m.cpu, addr)) return {};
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

    ProcessWindow(const Machine &m, const ProcessRegion &region) : start((region.address - kRamBase) / 8)
    {
        std::copy_n(m.ram.data() + start - padding, padding, data.begin());
        const auto encoded = region.slot->image();
        std::copy(encoded.begin(), encoded.end(), data.begin() + padding);
        std::copy_n(m.ram.data() + start + region.bytes, padding, data.begin() + padding + region.bytes);
    }

    void write_to(Machine &m, const ProcessRegion &region) const
    {
        region.slot->restore(data.data() + padding);
        std::copy_n(data.begin(), padding, m.ram.data() + start - padding);
        std::copy_n(data.begin() + padding + region.bytes, padding, m.ram.data() + start + region.bytes);
    }
};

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

bool is_mmio(uint32_t a) { return (a >= kPic && a < 0x02000000u) || (a >= kGspIoBase && a < kGspIoEnd); }

void put_px(Machine &m, int x, int y, uint16_t v)
{
    if (x >= 0 && x < kBitmapW && y >= 0 && y < kBitmapH) m.fb[static_cast<size_t>(y) * kBitmapW + x] = v;
}

uint16_t get_px(const Machine &m, int x, int y)
{
    if (x >= 0 && x < kBitmapW && y >= 0 && y < kBitmapH) return m.fb[static_cast<size_t>(y) * kBitmapW + x];
    return 0;
}

// A pixel the CPU draws: the color byte, under the palette of the DMA's palette register (as the board's VRAM writes)
uint16_t cpu_pixel(const Machine &m, uint32_t color) { return static_cast<uint16_t>((m.dma[8] & 0xFF) << 8 | (color & 0xFF)); }

int xy_x(uint32_t v) { return static_cast<int16_t>(v & 0xFFFF); }
int xy_y(uint32_t v) { return static_cast<int16_t>(v >> 16); }

// Skips the waits of the power-up info screen (DIAG.ASM CTMP_WAIT..CTMP2, a counted delay; the wait for a button
// after "CMOS INVALID" at CTMP1..CTMP0, which ends when the buttons differ from the ones saved in SWSET1) when the
// self-test is skipped. Runs at every dispatch while the game boots.
void intro_skip(gsp_t *c, void *user)
{
    auto &m = *static_cast<Machine *>(user);
    if (!m.skip_selftest) return;
    if (c->pc >= m.intro_lo && c->pc < m.intro_hi)
        c->r[0] = 1;
    else if (c->pc >= m.errwait_lo && c->pc < m.errwait_hi && m.swset1 >= kRamBase && m.swset1 < kRamEnd)
        put_bits(m.ram.data(), m.swset1 - kRamBase, 32, 0xFFFFFFFFu);
}

}  // namespace

bool Machine::set_io_map(unsigned mode)
{
    if (mode >= 5) return false;
    const auto &io = kIoMaps[mode];
    const char *names[] = {"_coin_addr", "_switch_addr", "_switch2_addr", "_watchdog_addr", "_dipswitch_addr",
                           "_sound_addr", "_soundirq_addr", "_coin_counter_addr"};
    const uint32_t values[] = {io.coins, io.sw, io.sw2, io.watchdog, io.dip, kSound, io.soundirq, io.coinctr};
    uint32_t slots[std::size(names)];
    for (size_t i = 0; i < std::size(names); ++i) {
        slots[i] = symbol(names[i]);
        if (!slots[i]) return false;
    }
    for (size_t i = 0; i < std::size(names); ++i) gsp_wr(&cpu, slots[i], 32, values[i]);
    vmux = static_cast<uint16_t>(mode);
    return true;
}

Machine *machine_of(gsp_t *c) { return reinterpret_cast<Machine *>(c->hw); }

bool Machine::bind_trap_vectors(std::string &error)
{
    // Compatibility destinations for the reset, DMA, display and trap entry points.
    constexpr const char *names[] = {
        "init_prog", "dma_irq", "wrom_int", "trap3_handler", "badtrap4", "badtrap5", "badtrap6", "badtrap7",
        "badtrap8", "badtrap9", "DIRQ", "badtrap11", "badtrap12", "badtrap13", "badtrap14", "badtrap15",
        "badtrap16", "badtrap17", "badtrap18", "badtrap19", "badtrap20", "badtrap21", "badtrap22", "badtrap23",
        "badtrap24", "badtrap25", "badtrap26", "badtrap27", "badtrap28", "badtrap29", "badtrap30", "badtrap31",
    };
    std::array<uint32_t, std::size(names)> targets{};
    for (size_t i = 0; i < targets.size(); ++i) {
        targets[i] = symbol(names[i]);
        if (!targets[i]) {
            error = std::string("missing trap entry: ") + names[i];
            return false;
        }
    }
    trap_targets_ = targets;
    return true;
}

uint32_t Machine::trap_target(int number)
{
    const auto index = static_cast<uint32_t>(number);
    if (trap_targets_[0] && index < trap_targets_.size()) return trap_targets_[index];
    return gsp_rd(&cpu, 0xffffffe0u - 32u * index, 32);
}

bool Machine::init(const std::string &prog_dir, std::string &error)
{
    {
        std::ifstream f(prog_dir + "/rom.bin", std::ios::binary | std::ios::ate);
        rom.clear();
        if (f) {
            rom.resize(static_cast<size_t>(f.tellg()));
            f.seekg(0);
            if (!f.read(reinterpret_cast<char *>(rom.data()), static_cast<std::streamsize>(rom.size()))) rom.clear();
        }
        if (rom.size() != kRomBytes) {
            error = prog_dir + "/rom.bin: missing or not " + std::to_string(kRomBytes) + " bytes";
            return false;
        }
    }
    {
        std::ifstream f(prog_dir + "/symbols.txt");
        std::string line;
        while (std::getline(f, line)) {
            std::istringstream in(line);
            std::string a, name;
            if (!(in >> a >> name)) continue;
            symbols.emplace(name, static_cast<uint32_t>(std::stoul(a, nullptr, 16)));  // the first one stays
        }
        if (symbols.empty()) {
            error = prog_dir + "/symbols.txt: missing";
            return false;
        }
    }
    ram.assign(kRamBytes, 0);
    cpu.audio_ram_base = 0;
    cpu.process_ram_base = 0;
    cpu.object_ram_base = 0;
    cpu.draw_ram_base = 0;
    cpu.draw_cursor_address = 0;
    cpu.palette_ram_base = 0;
    cpu.frame_timing_base = 0;
    cpu.roster_ram_base = 0;
    cpu.camera_ram_base = 0;
    gameplay_audio = {};
    processes = {};
    objects = {};
    draws = {};
    palettes = {};
    frame_timing = {};
    roster = {};
    fighter_motions = {};
    drones = {};
    fighter_animation_exits = {};
    for (size_t i = 0; i < legacy_fighter_animation_exits.size(); ++i)
        legacy_fighter_animation_exits[i] = symbol(game::fighter_animation_exit_symbols[i]);
    camera_positions = {};
    cmos.assign(kCmosBytes + 16, 0);
    fb.assign(static_cast<size_t>(kBitmapW) * kBitmapH, 0);
    colram.assign(kColors, 0);
    screen = {{fb.data(), kBitmapW, kBitmapH}, colram.data(), 0};
    direct_video = false;
    cpu.hw = reinterpret_cast<gsp_hw *>(this);
    game_ram_bytes = ram.data();
    // The PIC's serial data, decoding to game 430 (WrestleMania) and serial number 123456 by DIAG.ASM _read_pic_data:
    // bytes 0-2 = 130 * 581 + 15732, 3-6 = 464 * 4223 + 7463513, 7-9 = 352 * 7117 + 127984.
    const uint32_t a = 130u * 581u + 15732u, b = 464u * 4223u + 7463513u, x = 352u * 7117u + 127984u;
    for (int i = 0; i < 3; i++) pic_serial[i] = static_cast<uint8_t>(a >> (8 * i));
    for (int i = 0; i < 4; i++) pic_serial[3 + i] = static_cast<uint8_t>(b >> (8 * i));
    for (int i = 0; i < 3; i++) pic_serial[7 + i] = static_cast<uint8_t>(x >> (8 * i));
    intro_lo = symbol("CTMP_WAIT");
    intro_hi = symbol("CTMP2");
    errwait_lo = symbol("CTMP1");
    errwait_hi = symbol("CTMP0");
    swset1 = symbol("SWSET1");
    if (intro_lo && intro_hi > intro_lo && errwait_hi > errwait_lo && swset1) {
        cpu.trace = intro_skip;
        cpu.trace_user = this;
    }
    trap_targets_ = {};
    if (!gsp_nmodules && (!bind_trap_vectors(error) || !bind_gameplay_audio(error) || !bind_process_pool(error) ||
                          !bind_object_pool(error) || !bind_draw_queue(error) || !bind_palette_state(error) ||
                          !bind_frame_timing(error) || !bind_roster(error) || !bind_fighter_motion(error))) return false;
    gsp_reset(&cpu);
    return true;
}

uint32_t Machine::symbol(const std::string &name) const
{
    auto it = symbols.find(name);
    return it == symbols.end() ? 0 : it->second;
}

bool Machine::bind_gameplay_audio(std::string &error)
{
    if (cpu.audio_ram_base) return true;
    const auto base = symbol("chan1ram");
    if (base < kRamBase + sound_padding * 8 || base > kRamEnd - (GameplayAudio::bytes + sound_padding) * 8 ||
        (base & 15u)) {
        error = "invalid sound channel RAM bounds";
        return false;
    }
    using audio::ChannelField;
    constexpr std::array fields = {
        std::pair{"pri", ChannelField::priority}, std::pair{"dur", ChannelField::duration},
        std::pair{"scp", ChannelField::script}, std::pair{"snd", ChannelField::sound}
    };
    for (size_t i = 0; i < audio::Channels::count; ++i) {
        const auto name = "chan" + std::to_string(i + 1);
        for (const auto &[suffix, field] : fields) {
            const auto expected = base + (i * audio::Channels::stride + audio::Channels::offset(field)) * 8;
            if (symbol(name + suffix) == expected) continue;
            error = "invalid sound channel RAM layout: " + name + suffix;
            return false;
        }
    }
    constexpr std::array commentary_fields = {
        std::pair{"vincechan", GameplayAudio::speakers}, std::pair{"vincedur", GameplayAudio::speakers + 2},
        std::pair{"randychan", GameplayAudio::speakers + 4}, std::pair{"randydur", GameplayAudio::speakers + 6},
        std::pair{"howardchan", GameplayAudio::speakers + 8}, std::pair{"howarddur", GameplayAudio::speakers + 10},
        std::pair{"SOUNDSUP", GameplayAudio::mute}, std::pair{"LAST_VOICE", GameplayAudio::history},
        std::pair{"WHICH_LAST_VOICE", GameplayAudio::history_cursor}, std::pair{"REPEAT_STATE", GameplayAudio::repeat},
        std::pair{"ANNOUNCE_QUEUE", GameplayAudio::queue}, std::pair{"EOF_ANNOUNCE_QUEUE", GameplayAudio::queue_tail},
        std::pair{"NEXT_ANN_QUEUE", GameplayAudio::queue_tail}, std::pair{"CURRENT_ANN_QUEUE", GameplayAudio::queue_head},
        std::pair{"ENDLESS_SOUND", GameplayAudio::looping},
        std::pair{"doing_dcs_reset", GameplayAudio::resetting}, std::pair{"crowd_dummy_exists", GameplayAudio::crowd_task},
        std::pair{"repeat_mode_exists", GameplayAudio::repeat_task}, std::pair{"razor_swear_exists", GameplayAudio::swear_task},
        std::pair{"delay_code_a3_exists", GameplayAudio::delayed_task}, std::pair{"which_table", GameplayAudio::speech_table},
        std::pair{"which_one_first", GameplayAudio::first_choice}, std::pair{"hisclong", GameplayAudio::bytes},
    };
    for (const auto &[name, offset] : commentary_fields) {
        if (symbol(name) == base + offset * 8) continue;
        error = std::string("invalid commentary RAM layout: ") + name;
        return false;
    }
    cpu.audio_ram_base = base;
    gameplay_audio.restore(base, ram.data() + (base - kRamBase) / 8);
    return true;
}

bool Machine::bind_process_pool(std::string &error)
{
    if (cpu.process_ram_base) return true;
    const auto base = symbol("PRCSTR");
    if (symbol("ACTIVE") != kRamBase || symbol("FREE") != kRamBase + 32 || symbol("SFREE") != kRamBase + 64 ||
        base < kRamBase + GSP_PROCESS_HEADS_BITS + 32 ||
        base > kRamEnd - ProcessPool::normal_bits - ProcessPool::special_bits - 32 || (base & 63u) ||
        symbol("SPRCSTR") != base + ProcessPool::normal_bits) {
        error = "invalid process pool RAM layout";
        return false;
    }
    cpu.process_ram_base = base;
    restore_process_pool();
    return true;
}

void Machine::restore_process_pool()
{
    if (!cpu.process_ram_base) return;
    processes.restore_heads(ram.data());
    const auto base = (cpu.process_ram_base - kRamBase) / 8;
    for (unsigned i = 0; i < processes.slots.size(); ++i) {
        auto &slot = processes.slots[i];
        const auto *image = ram.data() + base + ProcessPool::offset_of(i) / 8;
        slot.clear_continuations();
        slot.restore(image);
        if (i < ProcessPool::normal_count)
            std::copy_n(image + GSP_PROCESS_TAUNT_WORD_BITS / 8, slot.round_taunt_word.bytes.size(),
                        slot.round_taunt_word.bytes.begin());
    }
}

game::ProcessSlot *Machine::process_slot(uint32_t address)
{
    if (!cpu.process_ram_base) return nullptr;
    const auto offset = address - cpu.process_ram_base;
    const auto index = ProcessPool::index_at(offset);
    if (index < ProcessPool::count && offset == ProcessPool::offset_of(index)) return &processes.slots[index];
    return nullptr;
}

uint32_t *Machine::process_link(uint32_t address)
{
    if (!cpu.process_ram_base) return nullptr;
    const auto head = address - kRamBase;
    if (head < GSP_PROCESS_HEADS_BITS && (head & 31u) == 0) return &processes.heads[head / 32];
    if (auto *slot = process_slot(address)) return &slot->next;
    return nullptr;
}

bool Machine::bind_object_pool(std::string &error)
{
    if (cpu.object_ram_base) return true;
    const auto start = symbol("OBJSTR"), end = symbol("dmaq0");
    constexpr auto heads = kRamBase + GSP_PROCESS_HEADS_BITS;
    if (symbol("OBJLST") != heads + ObjectPool::foreground * 32 || symbol("OFREE") != heads + ObjectPool::free * 32 ||
        symbol("BAKLST") != heads + ObjectPool::background * 32 || start < kRamBase + GSP_LIST_HEADS_BITS + 32 ||
        (start & 15) || end != start + GSP_OBJECT_POOL_BITS || end + 32 > symbol("PRCSTR")) {
        error = "invalid scene object RAM layout";
        return false;
    }
    cpu.object_ram_base = start;
    restore_object_pool();
    return true;
}

void Machine::restore_object_pool()
{
    if (!cpu.object_ram_base) return;
    std::copy_n(ram.data() + ProcessPool::head_bytes, ObjectPool::head_bytes, objects.head_data());
    std::copy_n(ram.data() + (cpu.object_ram_base - kRamBase) / 8, ObjectPool::bytes, objects.data());
}

bool Machine::bind_draw_queue(std::string &error)
{
    if (cpu.draw_ram_base) return true;
    const auto cursor = symbol("DMAQCUR"), first = symbol("dmaq0"), top = symbol("DMAQ");
    if (!cursor || cursor + 32 != symbol("OBJSTR") ||
        first != symbol("OBJSTR") + GSP_OBJECT_POOL_BITS ||
        top != first + DrawQueue::frame_capacity * DrawCommand::bits ||
        symbol("gndstat") != first + GSP_DRAW_QUEUE_BITS ||
        first + GSP_DRAW_QUEUE_BITS > symbol("PRCSTR")) {
        error = "invalid display queue RAM layout";
        return false;
    }
    cpu.draw_cursor_address = cursor;
    cpu.draw_ram_base = first;
    restore_draw_queue();
    return true;
}

void Machine::restore_draw_queue()
{
    if (!cpu.draw_ram_base) return;
    std::copy_n(ram.data() + (cpu.draw_ram_base - kRamBase) / 8, DrawQueue::byte_size, draws.data());
    std::copy_n(ram.data() + (cpu.draw_cursor_address - kRamBase) / 8,
                draws.manual_cursor_image.size(), draws.manual_cursor_image.data());
    const auto top = cpu.draw_ram_base + DrawQueue::frame_capacity * DrawCommand::bits;
    const auto consumed = top - cpu.r[GSP_B(14)];
    const auto pending = cpu.r[GSP_B(13)] + 1u;
    draws.active = cpu.r[GSP_B(12)] == eq::sys::DMAREGS && consumed % DrawCommand::bits == 0 &&
                   consumed <= top - cpu.draw_ram_base && pending <= DrawQueue::frame_capacity - consumed / DrawCommand::bits;
    if (draws.active) {
        draws.next = consumed / DrawCommand::bits;
        draws.submitted = draws.next + pending;
    }
}

void Machine::submit_draw(const DrawCommand &command)
{
    const auto words = command.words();
    std::copy(words.begin(), words.end(), dma);
    if (dma_draw) dma_draw(user, words.data());
    else cpu.io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
}

bool Machine::bind_palette_state(std::string &error)
{
    if (cpu.palette_ram_base) return true;
    const auto start = symbol("PALRAM");
    if (!start || (start & 15) || start <= symbol("gndstat") ||
        symbol("PALTRAM") != start + PaletteState::banks * eq::sys::PALRSIZ ||
        symbol("FADERAM") != start + GSP_PALETTE_RAM_BITS ||
        start + GSP_PALETTE_RAM_BITS >= symbol("PRCSTR")) {
        error = "invalid palette RAM layout";
        return false;
    }
    cpu.palette_ram_base = start;
    restore_palette_state();
    return true;
}

void Machine::restore_palette_state()
{
    if (!cpu.palette_ram_base) return;
    std::copy_n(ram.data() + (cpu.palette_ram_base - kRamBase) / 8, PaletteState::bytes, palettes.data());
}

bool Machine::bind_frame_timing(std::string &error)
{
    if (cpu.frame_timing_base) return true;
    constexpr auto first = kRamBase + GSP_FRAME_TIMING_OFFSET;
    constexpr const char *words[] = {"IRQSKYE", "dpageflip", "dirqtimer", "dirqcnt", "dirqdraw"};
    static_assert(std::size(words) == game::FrameTiming::count);
    for (unsigned i = 0; i < std::size(words); ++i) {
        if (symbol(words[i]) != first + i * 16) {
            error = "invalid frame timing word: " + std::string(words[i]);
            return false;
        }
    }
    if (symbol("dpage") != kRamBase + GSP_DISPLAY_PAGE_BITS ||
        symbol("ROLLING_COUNT") != first + GSP_ROLLING_FRAME_BITS ||
        first + GSP_ROLLING_FRAME_BITS + 16 > symbol("PALRAM")) {
        error = "invalid display page or frame counter layout";
        return false;
    }
    cpu.frame_timing_base = first;
    restore_frame_timing();
    return true;
}

void Machine::restore_frame_timing()
{
    if (!cpu.frame_timing_base) return;
    const auto start = (cpu.frame_timing_base - kRamBase) / 8;
    std::copy_n(ram.data() + start, game::FrameTiming::bytes, frame_timing.data());
    std::copy_n(ram.data() + GSP_DISPLAY_PAGE_BITS / 8, 2, frame_timing.page.bytes.data());
    std::copy_n(ram.data() + start + GSP_ROLLING_FRAME_BITS / 8, 2, frame_timing.rolling.bytes.data());
}

bool Machine::bind_roster(std::string &error)
{
    if (cpu.roster_ram_base) return true;
    const auto start = symbol("process_ptrs");
    if (start < cpu.process_ram_base + GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_SPECIAL_BITS ||
        start < kRamBase || start > kRamEnd - GSP_ROSTER_BITS || (start & 31) ||
        start + GSP_ROSTER_BITS != symbol("wres0_objs")) {
        error = "invalid active wrestler roster layout";
        return false;
    }
    cpu.roster_ram_base = start;
    restore_roster();
    return true;
}

void Machine::restore_roster()
{
    if (cpu.roster_ram_base)
        std::memcpy(roster.data(), ram.data() + (cpu.roster_ram_base - kRamBase) / 8, GSP_ROSTER_BITS / 8);
}

uint32_t *Machine::roster_slot(uint32_t address)
{
    const auto offset = address - cpu.roster_ram_base;
    return offset < GSP_ROSTER_BITS && (offset & 31) == 0 ? &roster[offset / 32] : nullptr;
}

bool Machine::bind_fighter_motion(std::string &error)
{
    if (cpu.camera_ram_base) return true;
    const auto base = symbol("fudge_x");
    constexpr auto stride = CameraPositions::entries * 32;
    if (!cpu.process_ram_base || !cpu.roster_ram_base ||
        base < cpu.roster_ram_base + GSP_ROSTER_BITS || base > kRamEnd - GSP_CAMERA_POS_BITS || (base & 15) ||
        symbol("fudge_y") != base + stride || symbol("fudge_z") != base + 2 * stride ||
        symbol("wrestler_x") != base + 32 || symbol("wrestler_y") != base + stride + 32 ||
        symbol("wrestler_z") != base + 2 * stride + 32 || symbol("match_time") != base + GSP_CAMERA_POS_BITS) {
        error = "invalid wrestler motion or camera position layout";
        return false;
    }
    cpu.camera_ram_base = base;
    restore_fighter_motion();
    return true;
}

void Machine::restore_fighter_motion()
{
    if (!cpu.camera_ram_base) return;
    const auto special = cpu.process_ram_base + GSP_PROCESS_NORMAL_BITS;
    for (size_t index = 0; index < fighter_motions.size(); ++index) {
        const auto offset = special - kRamBase + index * GSP_PROCESS_SPECIAL_STRIDE + GSP_PROCESS_HEADER_BITS;
        std::memcpy(&fighter_motions[index], ram.data() + offset / 8, FighterMotion::image_bytes);
        const auto drone_offset = offset - GSP_PROCESS_HEADER_BITS + GSP_DRONE_STATE_OFFSET;
        std::memcpy(&drones[index], ram.data() + drone_offset / 8, sizeof(game::DroneState));
        restore_fighter_animation_exit(static_cast<unsigned>(index));
    }
    std::memcpy(&camera_positions, ram.data() + (cpu.camera_ram_base - kRamBase) / 8, sizeof camera_positions);
}

void Machine::restore_fighter_animation_exit(unsigned index)
{
    auto &state = fighter_animation_exits[index];
    state.reset();
    const auto address = fighter_motions[index].activity.continuation.read();
    if (!address) return;
    const auto first = legacy_fighter_animation_exits.begin(), last = legacy_fighter_animation_exits.end();
    const auto found = std::find(first, last, address);
    if (found != last) state = static_cast<game::FighterAnimationExit>(found - first);
}

FighterMotion *Machine::fighter_motion(uint32_t address)
{
    const auto offset = address - cpu.process_ram_base - GSP_PROCESS_NORMAL_BITS;
    if (cpu.camera_ram_base && offset < GSP_PROCESS_SPECIAL_BITS && offset % GSP_PROCESS_SPECIAL_STRIDE == 0)
        return &fighter_motions[offset / GSP_PROCESS_SPECIAL_STRIDE];
    return nullptr;
}

void Machine::stop_display_commands()
{
    dma[1] = 0;
    cpu.io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
}

void Machine::prepare_display_window(uint16_t top, uint16_t bottom)
{
    win_t = dma[12] = top;
    win_b = dma[13] = bottom;
    dma[15] = 32;
}

void Machine::reset_display_output(bool erase)
{
    stop_display_commands();
    cmapsel = dma[8] = dma[14] = 0;
    win_l = 0;
    win_r = kBitmapW - 1;
    constexpr int rows = eq::sys::SCRNE / (8 * kBitmapW);
    static_assert(eq::sys::ERASECOL == 0);
    prepare_display_window(0, rows - 3);
    dma[15] = 0x30;
    dma[10] = dma[11] = video::kScale1x;
    if (!erase) return;
    if (sysctrl & kPalEnb) screen.erase_rows(0, rows);
    else {
        // Diagnostic palette-plane writes preserve the color byte.
        const auto end = fb.begin() + rows * kBitmapW;
        for (auto pixel = fb.begin(); pixel != end; ++pixel) *pixel &= 0xff;
    }
}

void Machine::show_display_page(uint16_t start, bool latch_scanline)
{
    cpu.io[9] = start;
    if (latch_scanline) cpu.io[0x1e] = start;
    screen.show(start);
}

game::SceneObject *Machine::scene_object(uint32_t address)
{
    const auto offset = address - cpu.object_ram_base;
    constexpr auto stride = ObjectPool::slot_bytes * 8;
    if (cpu.object_ram_base && offset < GSP_OBJECT_POOL_BITS && offset % stride == 0) return &objects.slots[offset / stride];
    return nullptr;
}

game::ObjectLong *Machine::object_link(uint32_t address)
{
    if (!cpu.object_ram_base) return nullptr;
    const auto head = address - (kRamBase + GSP_PROCESS_HEADS_BITS);
    if (head < ObjectPool::head_bytes * 8 && (head & 31u) == 0) return &objects.heads[head / 32];
    if (auto *slot = scene_object(address)) return &slot->next;
    return nullptr;
}

uint16_t Machine::read16(uint32_t a)
{
    gsp_t *c = &cpu;
    if (a >= kGspIoBase && a < kGspIoEnd) {
        const int i = static_cast<int>((a - kGspIoBase) >> 4);
        // VCOUNT: how far into the frame the CPU is (instructions used), as 289 lines (the game waits for lines on
        // it); HCOUNT: the next value of the noise sequence (next_hcount)
        if (i == 0x1D) return vcount();
        if (i == 0x1C) return next_hcount();
        return c->io[i];
    }
    if (a >= kDmaBase && a < kDmaEnd) {
        const int i = static_cast<int>((a - kDmaBase) >> 4);
        return i == 1 ? static_cast<uint16_t>(dma[1] & 0x7FFF) : dma[i];  // never busy: a blit is done at once
    }
    if (a >= kColramBase && a < kColramEnd) return colram[((a - kColramBase) >> 4) & (kColors - 1)];
    if (a >= kIoBase && a < kIoEnd) {
        const IoMap &io = kIoMaps[vmux < 5 ? vmux : 0];
        if (a == io.coins) return static_cast<uint16_t>(~coin_bits);
        if (a == io.sw) return static_cast<uint16_t>(~(player[0] | player[1] << 8));
        if (a == io.sw2) return static_cast<uint16_t>(~(player[2] | player[3] << 8));
        if (a == io.dip) {
            // active low; READ_DIP reverses the bits of each byte: the coinage (DPCOINAGE) is raw bits 14-12
            const uint16_t d = skip_selftest ? static_cast<uint16_t>(dip & ~0x0002u) : dip;
            return free_play ? static_cast<uint16_t>(d & ~0x7000u) : d;
        }
        if (a == io.soundirq)  // bit 12: PIC data (0 = there); bit 11: sound board ready; bit 10: 0 = a reply waits
            return static_cast<uint16_t>((pic_bit12 ? 1u << 12 : 0) | (1u << 11) | (sound.reply_count > 0 ? 0 : 1u << 10));
        return 0xFFFF;
    }
    if (a == kSound) return sound.read_reply();
    if (a == kPic) return pic_out;
    if (a == kVmux) return vmux;
    if (a == kSysctrl) return sysctrl;
    if (a == kCmapsel) return cmapsel;
    return 0xFFFF;
}

void Machine::reset_sound_line(bool held, bool direct)
{
    if (held != sound.reset_held) {
        if (direct) sound_event(user, {held ? audio::SoundEvent::reset_asserted : audio::SoundEvent::reset_released, 0});
        else if (sound_byte) sound_byte(user, held ? -1 : -2);
    }
    sound.reset(held);
}

void Machine::enable_pic(bool enabled)
{
    if (enabled && !pic_running) {
        pic_bit12 = 0;
        pic_last_cmd = -1;
        pic_index = 0;
    }
    pic_running = enabled;
}

bool Machine::try_reset_sound(uint32_t control)
{
    const auto &io = kIoMaps[vmux < 5 ? vmux : 0];
    if (!sound_event || control != io.coinctr || control == io.watchdog) return false;
    reset_sound_line(true, true);
    enable_pic(true);
    reset_sound_line(false, true);
    return true;
}

bool Machine::try_send_boot_pulse(uint32_t output, uint8_t byte)
{
    if (!sound_event || output != kSound) return false;
    sound_event(user, {audio::SoundEvent::boot_pulse, byte});
    sound.write_boot_pulse(byte);
    return true;
}

bool Machine::try_send_sound_command(uint32_t output, uint32_t status, uint16_t command)
{
    const auto &io = kIoMaps[vmux < 5 ? vmux : 0];
    if (!sound_event || output != kSound || status != io.soundirq ||
        sound.boot_pending || sound.reset_held) return false;

    // Project the board's final state for legacy status reads and snapshots.
    sound.write_command(command);
    sound_event(user, {audio::SoundEvent::command_word, command});
    return true;
}

void Machine::write16(uint32_t a, uint16_t v)
{
    gsp_t *c = &cpu;
    if (a >= kGspIoBase && a < kGspIoEnd) {
        const int i = static_cast<int>((a - kGspIoBase) >> 4);
        if (i == 0x12) {  // INTPEND: writing 0 clears DI / WV
            c->io[i] &= static_cast<uint16_t>(~(~v & (GSP_INT_DI | GSP_INT_WV)));
            return;
        }
        c->io[i] = v;
        return;
    }
    if (a >= kDmaBase && a < kDmaEnd) {
        const int i = static_cast<int>((a - kDmaBase) >> 4);
        dma[i] = v;
        if (i == 12 || i == 13) {  // the window: left/right, or top/bottom with bit 5 of DMA[15]
            if (dma[15] & 0x20) (i == 12 ? win_t : win_b) = v;
            else (i == 12 ? win_l : win_r) = v;
        }
        if (i == 1) {  // DMACTRL: the blit, drawn by the engine (it sets the DMA interrupt's pending bit when done)
            if (dma_draw) {
                uint16_t regs[12];
                std::memcpy(regs, dma, sizeof regs);
                dma_draw(user, regs);
            } else {
                c->io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
            }
        }
        return;
    }
    if (a >= kColramBase && a < kColramEnd) {
        colram[((a - kColramBase) >> 4) & (kColors - 1)] = v & 0x7FFF;
        return;
    }
    if (a >= kIoBase && a < kIoEnd) {
        const IoMap &io = kIoMaps[vmux < 5 ? vmux : 0];
        if (a == io.coinctr && a != io.watchdog) {
            reset_sound_line((v & 0x10) != 0, false);
            enable_pic((v & 0x20) != 0);
        }
        return;
    }
    if (a == kPic) {
        // bit 4 set: acknowledge (status bit 12 goes high); clear: command v & 15 presents its byte (bit 12 low) -
        // 0 the next serial number byte, 15 an echo
        if (!pic_running) return;
        if (v & 0x10) {
            if (pic_last_cmd == 0) pic_index++;
            else if (v == 0x10) pic_index = 0;
            pic_bit12 = 1;
            pic_last_cmd = -1;
        } else {
            const int cmd = v & 15;
            pic_out = cmd == 0 ? pic_serial[pic_index & 15] : cmd == 15 ? 0x0F : 0;
            pic_bit12 = 0;
            pic_last_cmd = cmd;
        }
        return;
    }
    if (a == kSound) {
        const auto b = static_cast<uint8_t>(v);
        if (sound_byte) sound_byte(user, b);
        sound.write_byte(b);
        return;
    }
    if (a == kVmux) {
        vmux = v & 7;
        return;
    }
    if (a == kSysctrl) {
        sysctrl = v;
        return;
    }
    if (a == kCmapsel) {
        cmapsel = v;
        dma[8] = v;
    }
}

namespace {
constexpr uint32_t kStateMagic = 0x334D5746u;  // "FWM3" (FWM2 + CMOS, the sound queue, VCOUNT's base, the caller's)
}

std::pair<game::PresentationWords, unsigned> Machine::legacy_presentation_words(const game::PresentationContinuation &task) const
{
    if (const auto *hint = std::get_if<game::RoundHint>(&task))
        return {{hint->winner, hint->saved_a9, symbol("LIFEBAR::__blk375#not_end.after_show_dufus_messages")}, 3};
    if (const auto *zoom = std::get_if<game::HintBoxZoom>(&task))
        return {{zoom->box, zoom->step, zoom->scale}, 3};
    if (const auto *slide = std::get_if<game::PowerupSlide>(&task))
        return {{slide->y, slide->choice, slide->request, slide->side, symbol("__blk526#wait_die")}, 5};
    if (const auto *bar = std::get_if<game::AwardBarSlide>(&task))
        return {{bar->velocity, bar->target}, 2};
    if (const auto *bonus = std::get_if<game::BonusMessageSlide>(&task)) {
        if (bonus->remaining) return {{bonus->remaining, bonus->side}, 2};
        return {{bonus->side}, 1};
    }
    if (const auto *name = std::get_if<game::DelayedMoveName>(&task)) return {{name->image}, 1};
    if (const auto *copy = std::get_if<game::PerfectCopy>(&task)) return {{copy->image}, 1};
    if (const auto *sparkle = std::get_if<game::SparkleTrack>(&task)) return {{sparkle->point}, 1};
    if (const auto *batch = std::get_if<game::DissolveBatch>(&task)) return {{batch->remaining}, 1};
    if (const auto *scale = std::get_if<game::ScreenScaleRestore>(&task)) return {{scale->ground, scale->display_type}, 2};
    if (const auto *panel = std::get_if<game::PanelTransition>(&task))
        return {{game::legacy_panel_return(panel->exit), panel->image_task}, panel->words()};
    if (const auto *prompt = std::get_if<game::MatchPrompt>(&task))
        return game::legacy_match_prompt_words(*prompt);
    if (const auto *nested = std::get_if<game::NestedScreenContinuation>(&task))
        return {{game::legacy_nested_screen_return(nested->exit)}, 1};
    const bool opening = std::get<game::RoundCurtain>(task) == game::RoundCurtain::opening;
    return {{symbol(opening ? "LIFEBAR::dont_update_clock.after_open_vert_screen_line"
                            : "LIFEBAR::NO_LOWER.after_close_vert_screen_line")}, 1};
}

void Machine::project_presentation_taunt_word(uint32_t owner, uint32_t stack, const game::PresentationContinuation &task)
{
    if (owner - cpu.process_ram_base >= GSP_PROCESS_NORMAL_BITS) return;
    const auto index = (owner + GSP_PROCESS_TAUNT_WORD_BITS - stack) / 32;
    if (index >= game::PresentationWords{}.size()) return;
    const auto [words, size] = legacy_presentation_words(task);
    if (index < size) process_slot(owner)->round_taunt_word.set(words[index]);
}

bool Machine::save_state(const std::string &path, const std::string &extra) const
{
    std::FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = true;
    auto put = [&](const void *p, size_t n) { ok = ok && std::fwrite(p, 1, n, f) == n; };
    put(&kStateMagic, 4);
    if (const auto timer = process_frame.display_timer) {
        // The board-format screen wait carries its saved timer in A0.
        uint32_t saved_registers[std::size(cpu.r)];
        std::copy(std::begin(cpu.r), std::end(cpu.r), saved_registers);
        saved_registers[0] = *timer;
        put(saved_registers, sizeof saved_registers);
    } else put(cpu.r, sizeof cpu.r);
    put(&cpu.pc, 4);
    put(&cpu.st_rest, 4);
    const uint8_t flags[8] = {cpu.n, cpu.c, cpu.z, cpu.v, cpu.fs[0], cpu.fs[1], cpu.fe[0], cpu.fe[1]};
    put(flags, 8);
    put(&cpu.budget, 4);
    put(cpu.io, sizeof cpu.io);
    put(dma, sizeof dma);
    const uint16_t regs[7] = {win_l, win_r, win_t, win_b, cmapsel, sysctrl, vmux};
    put(regs, sizeof regs);
    const int pic[4] = {pic_running, pic_bit12, pic_last_cmd, pic_index};
    put(pic, sizeof pic);
    put(pic_serial, sizeof pic_serial);
    put(&pic_out, 1);
    put(&frames, 8);
    put(&hcount_seed, 4);
    visit_snapshot_ram(put);
    put(fb.data(), fb.size() * 2);
    put(colram.data(), colram.size() * 2);
    put(cmos.data(), cmos.size());
    const int snd[4] = {sound.have_high, sound.boot_pending, sound.reset_held, sound.reply_count};
    put(snd, sizeof snd);
    put(&sound.high, 2);
    put(sound.replies, sizeof sound.replies);
    put(&vcount_base, 4);
    put(extra.data(), extra.size());
    return std::fclose(f) == 0 && ok;
}

bool Machine::load_state(const std::string &path, std::string *extra)
{
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = true;
    auto get = [&](void *p, size_t n) { ok = ok && std::fread(p, 1, n, f) == n; };
    uint32_t magic = 0;
    get(&magic, 4);
    if (!ok || magic != kStateMagic) {
        std::fclose(f);
        return false;
    }
    get(cpu.r, sizeof cpu.r);
    get(&cpu.pc, 4);
    get(&cpu.st_rest, 4);
    uint8_t flags[8];
    get(flags, 8);
    cpu.n = flags[0], cpu.c = flags[1], cpu.z = flags[2], cpu.v = flags[3];
    cpu.fs[0] = flags[4], cpu.fs[1] = flags[5], cpu.fe[0] = flags[6], cpu.fe[1] = flags[7];
    get(&cpu.budget, 4);
    get(cpu.io, sizeof cpu.io);
    get(dma, sizeof dma);
    uint16_t regs[7];
    get(regs, sizeof regs);
    win_l = regs[0], win_r = regs[1], win_t = regs[2], win_b = regs[3], cmapsel = regs[4], sysctrl = regs[5], vmux = regs[6];
    int pic[4];
    get(pic, sizeof pic);
    pic_running = pic[0], pic_bit12 = pic[1], pic_last_cmd = pic[2], pic_index = pic[3];
    get(pic_serial, sizeof pic_serial);
    get(&pic_out, 1);
    get(&frames, 8);
    get(&hcount_seed, 4);
    get(ram.data(), ram.size());
    get(fb.data(), fb.size() * 2);
    get(colram.data(), colram.size() * 2);
    get(cmos.data(), cmos.size());
    int snd[4];
    get(snd, sizeof snd);
    sound.have_high = snd[0], sound.boot_pending = snd[1], sound.reset_held = snd[2], sound.reply_count = snd[3];
    get(&sound.high, 2);
    get(sound.replies, sizeof sound.replies);
    get(&vcount_base, 4);
    if (extra) {  // the rest: the caller's
        extra->clear();
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) extra->append(buf, n);
    }
    std::fclose(f);
    if (ok && cpu.audio_ram_base) gameplay_audio.restore(cpu.audio_ram_base, ram.data() + (cpu.audio_ram_base - kRamBase) / 8);
    if (ok) {
        restore_process_pool();
        restore_object_pool();
        restore_draw_queue();
        restore_palette_state();
        restore_frame_timing();
        restore_roster();
        restore_fighter_motion();
        screen.show(cpu.io[9]);
    }
    return ok;
}

uint32_t io_read(Machine &m, gsp_t *c, uint32_t addr, int bits)
{
    if (addr >= kRomBase) return get_bits(m.rom.data(), addr - kRomBase, bits);
    if (addr >= kCmosBase && addr < kCmosEnd) return get_bits(m.cmos.data(), addr - kCmosBase, bits);
    if (addr < kVramEnd) {
        if (m.vram_read) m.vram_read(m.user, c->pc, addr, bits);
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
        uint32_t v = m.read16(base);
        if (shift + bits > 16) {
            uint16_t hi = m.read16(base + 16);
            // WAIT_110 (ATTRACT.ASM, the DCS logo) waits for the DMA with a 32-bit read of DMACTRL: its sign is bit 15
            // of DMASAGL. The DMA is never busy here, so neither half says busy.
            if (base == kDmaBase + 16) hi &= 0x7FFF;
            v |= static_cast<uint32_t>(hi) << 16;
        }
        if (shift + bits > 32) return (v >> shift) | (static_cast<uint32_t>(m.read16(base + 32)) << (32 - shift));
        v >>= shift;
        return bits >= 32 ? v : v & ((1u << bits) - 1);
    }
    return 0;
}

void io_write(Machine &m, gsp_t *c, uint32_t addr, int bits, uint32_t value)
{
    if (addr >= kCmosBase && addr < kCmosEnd) {
        put_bits(m.cmos.data(), addr - kCmosBase, bits, value);
        return;
    }
    if (addr < kVramEnd) {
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
            m.write16(base, static_cast<uint16_t>(value));
        } else if (shift == 0 && bits == 32) {
            m.write16(base, static_cast<uint16_t>(value));
            m.write16(base + 16, static_cast<uint16_t>(value >> 16));
        } else {  // a part of a register (single-bit INTENB / INTPEND updates)
            const uint32_t mask = (bits >= 32 ? 0xFFFFFFFFu : (1u << bits) - 1) << shift;
            uint32_t old = m.read16(base);
            if (shift + bits > 16) old |= static_cast<uint32_t>(m.read16(base + 16)) << 16;
            const uint32_t nv = (old & ~mask) | ((value << shift) & mask);
            if (base >= kGspIoBase && ((base - kGspIoBase) >> 4) == 0x12) {  // INTPEND: only written bits clear
                const uint16_t clr = static_cast<uint16_t>(mask & ~(value << shift));
                c->io[0x12] &= static_cast<uint16_t>(~(clr & (GSP_INT_DI | GSP_INT_WV)));
                return;
            }
            m.write16(base, static_cast<uint16_t>(nv));
            if (shift + bits > 16) m.write16(base + 16, static_cast<uint16_t>(nv >> 16));
        }
    }
    // ROM and anything unmapped: ignored
}

}  // namespace wwf::machine

using wwf::machine::Machine;
using namespace wwf::machine;

extern "C" {

uint32_t gsp_trap_target(gsp_t *c, int number)
{
    return machine_of(c)->trap_target(number);
}

uint32_t gsp_read(gsp_t *c, uint32_t addr, int bits)
{
    Machine &m = *machine_of(c);
    if (addr >= kRamBase && addr < kRamEnd) {
        if ((c->process_ram_base || c->object_ram_base) && addr < kRamBase + GSP_LIST_HEADS_BITS) {
            const auto window = list_window(m);
            return get_bits(window.data(), addr - kRamBase, bits);
        }
        if (const auto region = projected_region(m, addr, bits); region.bytes) {
            if (addr < region.start) {
                const auto low = region.start - addr;
                return gsp_read(c, addr, low) | (gsp_read(c, region.start, bits - low) << low);
            }
            const auto offset = addr - region.start;
            const auto size = std::min<uint32_t>(bits, region.length - offset);
            const auto low = get_bits(region.bytes, offset, size);
            if (size == static_cast<uint32_t>(bits)) return low;
            return low | (gsp_read(c, addr + size, bits - size) << size);
        }
        if (overlaps_objects(c, addr, bits)) {
            const auto offset = addr - c->object_ram_base;
            if (offset < GSP_OBJECT_POOL_BITS && offset + bits <= GSP_OBJECT_POOL_BITS)
                return get_bits(m.objects.data(), offset, bits);
            const ObjectEdge edge(m, addr >= c->object_ram_base);
            return get_bits(edge.data.data(), edge.offset(addr), bits);
        }
        if (const auto region = process_region(m, addr, bits); region.bytes) {
            const ProcessWindow window(m, region);
            return get_bits(window.data.data(), addr + ProcessWindow::padding * 8 - region.address, bits);
        }
        if (gsp_overlaps_gameplay_audio(c, addr, bits)) {
            const auto start = (c->audio_ram_base - kRamBase) / 8;
            const auto window = sound_window(m, start);
            return get_bits(window.data(), addr + sound_padding * 8 - c->audio_ram_base, bits);
        }
        return get_bits(m.ram.data(), addr - kRamBase, bits);
    }
    return io_read(m, c, addr, bits);
}

void gsp_write(gsp_t *c, uint32_t addr, int bits, uint32_t value)
{
    if (addr == 0x010E7450u && std::getenv("WWF_ZVEL_TRACE"))
        std::fprintf(stderr, "zvel slow %08X pc %08X\n", value, c->pc);
    Machine &m = *machine_of(c);
    if (addr >= kRamBase && addr < kRamEnd) {
        if ((c->process_ram_base || c->object_ram_base) && addr < kRamBase + GSP_LIST_HEADS_BITS) {
            auto window = list_window(m);
            put_bits(window.data(), addr - kRamBase, bits, value);
            restore_list_window(m, window);
            return;
        }
        if (const auto region = projected_region(m, addr, bits); region.bytes) {
            if (addr < region.start) {
                const auto low = region.start - addr;
                gsp_write(c, addr, low, value);
                gsp_write(c, region.start, bits - low, value >> low);
                return;
            }
            const auto offset = addr - region.start;
            const auto size = std::min<uint32_t>(bits, region.length - offset);
            put_bits(region.bytes, offset, size, value);
            if (region.fighter < ProcessPool::special_count && offset < continuation_offset + 32 &&
                offset + size > continuation_offset)
                m.restore_fighter_animation_exit(region.fighter);
            if (size < static_cast<uint32_t>(bits)) gsp_write(c, addr + size, bits - size, value >> size);
            return;
        }
        if (overlaps_objects(c, addr, bits)) {
            const auto offset = addr - c->object_ram_base;
            if (offset < GSP_OBJECT_POOL_BITS && offset + bits <= GSP_OBJECT_POOL_BITS) {
                put_bits(m.objects.data(), offset, bits, value);
            } else {
                const bool at_end = addr >= c->object_ram_base;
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
        if (gsp_overlaps_gameplay_audio(c, addr, bits)) {
            const auto start = (c->audio_ram_base - kRamBase) / 8;
            auto window = sound_window(m, start);
            put_bits(window.data(), addr + sound_padding * 8 - c->audio_ram_base, bits, value);
            m.gameplay_audio.restore(c->audio_ram_base, window.data() + sound_padding);
            std::copy_n(window.begin(), sound_padding, m.ram.data() + start - sound_padding);
            std::copy_n(window.end() - sound_padding, sound_padding, m.ram.data() + start + GameplayAudio::bytes);
            return;
        }
        put_bits(m.ram.data(), addr - kRamBase, bits, value);
        return;
    }
    io_write(m, c, addr, bits, value);
}


// B-file graphics registers: SADDR b0, SPTCH b1, DADDR b2, DPTCH b3, OFFSET b4, DYDX b7, COLOR0 b8, COLOR1 b9.
#define GR(c, n) ((c)->r[GSP_B(n)])

void gsp_pixt_to_xy(gsp_t *c, uint32_t value, uint32_t xy)
{
    Machine &m = *machine_of(c);
    put_px(m, xy_x(xy), xy_y(xy), cpu_pixel(m, value));
}

void gsp_drav(gsp_t *c, int rs, int rd)
{
    Machine &m = *machine_of(c);
    const uint32_t p = c->r[rd];
    put_px(m, xy_x(p), xy_y(p), cpu_pixel(m, GR(c, 9)));
    const uint32_t inc = c->r[rs];
    c->r[rd] = ((p + (inc & 0xFFFF)) & 0xFFFF) | ((((p >> 16) + (inc >> 16)) & 0xFFFF) << 16);
}

void gsp_fill(gsp_t *c, int xy)
{
    Machine &m = *machine_of(c);
    const uint32_t dydx = GR(c, 7);
    const int dx = static_cast<int>(dydx & 0xFFFF), dy = static_cast<int>(dydx >> 16);
    if (xy) {
        const uint32_t d = GR(c, 2);
        const uint16_t px = cpu_pixel(m, GR(c, 9));
        for (int y = 0; y < dy; y++)
            for (int x = 0; x < dx; x++) put_px(m, xy_x(d) + x, xy_y(d) + y, px);
        return;
    }
    const uint32_t daddr = GR(c, 2), pitch = GR(c, 3);
    if (c->io[0x08] & 0x0800) {
        // the VRAM shift-register mode (DPYCTL SRT): each write copies the erase line into whole rows of `pitch`
        // bits - the page erase of the display interrupt (to 0)
        const int lines = static_cast<int>(pitch / 4096u);
        int row = static_cast<int>(daddr >> 12), n = dy * (lines ? lines : 1);
        if (row < 0) {
            n += row;
            row = 0;
        }
        if (row + n > kBitmapH) n = kBitmapH - row;
        if (n > 0) std::fill(m.fb.begin() + static_cast<size_t>(row) * kBitmapW, m.fb.begin() + static_cast<size_t>(row + n) * kBitmapW, 0);
        return;
    }
    const int psize = c->io[0x15] ? c->io[0x15] : 8;
    for (int y = 0; y < dy; y++)
        for (int x = 0; x < dx; x++)
            gsp_write(c, daddr + static_cast<uint32_t>(y) * pitch + static_cast<uint32_t>(x * psize), psize, GR(c, 9));
}

void gsp_pixblt_b_xy(gsp_t *c)
{
    // a binary (1 bit a pixel) source drawn as COLOR1 / COLOR0 at XY; COLOR0 not drawn in the transparent mode
    Machine &m = *machine_of(c);
    const uint32_t src = GR(c, 0), spitch = GR(c, 1), d = GR(c, 2), dydx = GR(c, 7);
    const bool transparent = (c->io[0x0B] & 0x20) != 0;
    const uint16_t on = cpu_pixel(m, GR(c, 9)), off = cpu_pixel(m, GR(c, 8));
    for (int y = 0; y < static_cast<int>(dydx >> 16); y++)
        for (int x = 0; x < static_cast<int>(dydx & 0xFFFF); x++) {
            const uint32_t bit = gsp_read(c, src + static_cast<uint32_t>(y) * spitch + static_cast<uint32_t>(x), 1);
            if (bit || !transparent) put_px(m, xy_x(d) + x, xy_y(d) + y, bit ? on : off);
        }
}

void gsp_line(gsp_t *, int) {}  // LINE: only in a diagnostics screen the game never shows

uint32_t gsp_cvxyl(gsp_t *c, uint32_t xy)
{
    const int psize = c->io[0x15] ? c->io[0x15] : 8;
    return GR(c, 4) + static_cast<uint32_t>(xy_y(xy)) * GR(c, 3) + static_cast<uint32_t>(xy_x(xy) * psize);
}

}  // extern "C"

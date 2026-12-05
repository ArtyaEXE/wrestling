// Boundary access over the game's memory: game::read_memory / game::write_memory against the
// reference's gsp_read / gsp_write (the machine model still keeps its own copies of the six RAM
// paths). Each address runs on two identical machines; the whole state must stay equal after a
// write, so an edge that one implementation handles differently fails here.
#include "game/execution.h"
#include "game/ram_access.h"
#include "game/vram.h"
#include "game/process_pool.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace {
using namespace wwf;
using namespace wwf::game;
using namespace wwf::machine;

std::vector<uint8_t> raw_state(const Machine &m)
{
    std::vector<uint8_t> out;
    out.reserve(m.ram.size() + (1u << 20));
    const auto add = [&out](const void *data, size_t bytes) {
        const auto *p = static_cast<const uint8_t *>(data);
        out.insert(out.end(), p, p + bytes);
    };
    add(m.ram.data(), m.ram.size());
    for (unsigned i = 0; i < ProcessPool::count; ++i) {
        const auto slot = m.processes.slots[i].image();
        add(slot.data(), slot.size());
    }
    add(m.objects.data(), ObjectPool::bytes);
    add(m.draws.data(), DrawQueue::byte_size);
    add(m.palettes.data(), PaletteState::bytes);
    add(m.frame_timing.data(), FrameTiming::bytes);
    add(m.roster.data(), m.roster.size() * sizeof(uint32_t));
    add(m.fighter_motions.data(), sizeof(FighterMotion) * m.fighter_motions.size());
    add(m.drones.data(), sizeof(DroneState) * m.drones.size());
    add(&m.camera_positions, sizeof m.camera_positions);
    add(m.cmos.data(), m.cmos.size());
    add(m.fb.data(), m.fb.size() * sizeof(uint16_t));
    add(m.colram.data(), m.colram.size() * sizeof(uint16_t));
    add(m.cpu.io, sizeof m.cpu.io);
    add(m.dma, sizeof m.dma);
    add(&m.win_l, sizeof m.win_l);
    add(&m.win_r, sizeof m.win_r);
    add(&m.win_t, sizeof m.win_t);
    add(&m.win_b, sizeof m.win_b);
    add(&m.cmapsel, sizeof m.cmapsel);
    add(&m.sysctrl, sizeof m.sysctrl);
    add(&m.vmux, sizeof m.vmux);
    add(&m.pic_running, sizeof m.pic_running);
    add(m.pic_serial, sizeof m.pic_serial);
    add(&m.pic_out, sizeof m.pic_out);
    if (m.cpu.audio_ram_base) {
        const auto bytes = m.gameplay_audio.image(m.cpu.audio_ram_base);
        add(bytes.data(), bytes.size());
    }
    return out;
}

std::vector<uint32_t> boundary_addresses(const Machine &m)
{
    std::vector<uint32_t> anchors;
    const auto add = [&anchors](uint32_t a) {
        if (a) anchors.push_back(a);
    };
    add(kRamBase);
    add(kRamBase + GSP_LIST_HEADS_BITS);
    const auto process = m.cpu.process_ram_base;
    if (process) {
        add(process);
        add(process + GSP_PROCESS_HEADS_BITS);
        add(process + GSP_PROCESS_HEADER_BITS);
        add(process + GSP_PROCESS_TAUNT_WORD_BITS);
        add(process + GSP_PROCESS_TAUNT_WORD_BITS + 32);
        add(process + GSP_PROCESS_NORMAL_STRIDE);
        add(process + GSP_PROCESS_TAUNT_WORD_BITS + GSP_PROCESS_NORMAL_STRIDE);
        add(process + GSP_PROCESS_NORMAL_BITS);
        add(process + GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_HEADER_BITS);
        add(process + GSP_PROCESS_NORMAL_BITS + GSP_DRONE_STATE_OFFSET);
        add(process + GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_SPECIAL_STRIDE);
    }
    if (const auto timing = m.cpu.frame_timing_base) {
        add(timing);
        add(timing + GSP_FRAME_TIMING_BITS);
        add(timing + GSP_ROLLING_FRAME_BITS);
        add(timing + GSP_ROLLING_FRAME_BITS + 16);
    }
    add(kRamBase + GSP_DISPLAY_PAGE_BITS);
    add(m.cpu.palette_ram_base);
    add(m.cpu.palette_ram_base + GSP_PALETTE_RAM_BITS);
    add(m.cpu.roster_ram_base);
    add(m.cpu.roster_ram_base + GSP_ROSTER_BITS);
    add(m.cpu.camera_ram_base);
    add(m.cpu.camera_ram_base + GSP_CAMERA_POS_BITS);
    add(m.cpu.draw_cursor_address);
    add(m.cpu.draw_ram_base);
    add(m.cpu.draw_ram_base + GSP_DRAW_QUEUE_BITS);
    add(m.cpu.object_ram_base);
    add(m.cpu.object_ram_base + GSP_OBJECT_POOL_BITS);
    add(m.cpu.audio_ram_base);
    add(m.cpu.audio_ram_base + GSP_GAMEPLAY_AUDIO_BITS);
    add(kRamEnd);
    // outside work RAM: the program ROM, CMOS, VRAM, the image ROM, the board's registers
    anchors.push_back(kRomBase);
    anchors.push_back(kRomBase + 0x100000);
    anchors.push_back(kCmosBase);
    anchors.push_back(kCmosEnd - 16);
    anchors.push_back(0x0u);
    anchors.push_back(kVramEnd - 64);
    anchors.push_back(0x02000000u);
    anchors.push_back(0x02800000u - 64);
    anchors.push_back(kPic);
    anchors.push_back(kSound);
    anchors.push_back(kVmux);
    anchors.push_back(kIoBase);
    anchors.push_back(kColramBase);
    anchors.push_back(kDmaBase);
    anchors.push_back(kCmapsel);
    anchors.push_back(kSysctrl);
    anchors.push_back(kGspIoBase + 0x10);   // INTENB
    anchors.push_back(kGspIoBase + 0x120);  // INTPEND: only written bits clear
    return anchors;
}
}  // namespace

int check_boundaries()
{
    using namespace wwf;
    using namespace wwf::game;
    using namespace wwf::machine;
    Machine reference;
    std::string error;
    if (!reference.init("../../xlat", error)) {
        std::fprintf(stderr, "machine init: %s\n", error.c_str());
        return 2;
    }
    // The bench links the translated modules, so init left the typed regions unbound (the standalone
    // game binds them): bind them here so the six RAM paths are exercised.
    for (size_t i = 0; i < reference.ram.size(); ++i)
        reference.ram[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFF);
    if (!reference.bind_gameplay_audio(error) || !reference.bind_process_pool(error) ||
        !reference.bind_object_pool(error) || !reference.bind_draw_queue(error) ||
        !reference.bind_palette_state(error) || !reference.bind_frame_timing(error) || !reference.bind_roster(error) ||
        !reference.bind_fighter_motion(error)) {
        std::fprintf(stderr, "region bind: %s\n", error.c_str());
        return 2;
    }
    Machine game = reference;
    game.cpu.hw = reinterpret_cast<gsp_hw *>(&game);

    constexpr uint32_t offsets[] = {0xFFFFFFDFu, 0xFFFFFFE0u, 0xFFFFFFEFu, 0xFFFFFFF0u, 0xFFFFFFF7u, 0xFFFFFFF8u,
                                    0xFFFFFFFCu, 0xFFFFFFFFu, 0, 1, 4, 7, 8, 16, 32, 64};
    constexpr int widths[] = {1, 5, 8, 13, 16, 24, 32};
    const auto anchors = boundary_addresses(reference);
    unsigned reads = 0, writes = 0;
    for (const auto anchor : anchors) {
        for (const auto offset : offsets) {
            const auto address = anchor + offset;
            for (const int width : widths) {
                const auto expected = gsp_read(&reference.cpu, address, width);
                const auto actual = read_memory(game, address, width);
                if (actual != expected) {
                    std::fprintf(stderr, "read %08X/%d: reference %08X, game %08X\n", address, width, expected, actual);
                    return 1;
                }
                ++reads;
            }
        }
    }
    std::vector<uint8_t> left, right;
    constexpr uint32_t values[] = {0xFFFFFFFFu, 0xA5C3F00Fu};
    for (const auto anchor : anchors) {
        for (const auto offset : offsets) {
            const auto address = anchor + offset;
            for (const int width : widths) {
                for (const auto value : values) {
                    gsp_write(&reference.cpu, address, width, value);
                    write_memory(game, address, width, value);
                    left = raw_state(reference);
                    right = raw_state(game);
                    if (left != right) {
                        std::fprintf(stderr, "write %08X/%d = %08X: state differs\n", address, width, value);
                        return 1;
                    }
                    if (reference.fighter_animation_exits != game.fighter_animation_exits ||
                        reference.legacy_fighter_animation_exits != game.legacy_fighter_animation_exits) {
                        std::fprintf(stderr, "write %08X/%d = %08X: animation exits differ\n", address, width, value);
                        return 1;
                    }
                    ++writes;
                }
            }
        }
    }
    // FILL: the page erase (shift-register mode) and the pixel fill, reference against game.
    struct FillCase { int xy; uint32_t daddr, pitch, dydx, color; bool shift; int psize; };
    const FillCase fills[] = {
        {0, 0x00002000u, 0x2000u, (3u << 16) | 1u, 0x00, true, 8},
        {0, 0x00012000u, 4096u, (4u << 16) | 3u, 0x1Fu, false, 8},
        {1, (100u << 16) | 200u, 0u, (4u << 16) | 6u, 0x1234u, false, 8},
    };
    unsigned fills_done = 0;
    for (const auto &fill : fills) {
        for (Machine *m : {&reference, &game}) {
            m->cpu.r[GSP_B(2)] = fill.daddr;
            m->cpu.r[GSP_B(3)] = fill.pitch;
            m->cpu.r[GSP_B(7)] = fill.dydx;
            m->cpu.r[GSP_B(9)] = fill.color;
            m->cpu.io[0x08] = fill.shift ? 0x0800 : 0;
            m->cpu.io[0x15] = static_cast<uint16_t>(fill.psize);
        }
        gsp_fill(&reference.cpu, fill.xy);
        wwf::game::fill_region(&game.cpu, fill.xy);
        left = raw_state(reference);
        right = raw_state(game);
        if (left != right) {
            std::fprintf(stderr, "fill xy=%d %08X/%d: state differs\n", fill.xy, fill.daddr, fill.psize);
            return 1;
        }
        ++fills_done;
    }
    // Fault reporting: the game's copy sets the same fields as the reference's gsp_unimplemented.
    Machine ref_fault = reference, game_fault = game;
    ref_fault.cpu.hw = reinterpret_cast<gsp_hw *>(&ref_fault);
    game_fault.cpu.hw = reinterpret_cast<gsp_hw *>(&game_fault);
    gsp_unimplemented(&ref_fault.cpu, 0x00112233u, "test fault");
    wwf::game::fault(&game_fault.cpu, 0x00112233u, "test fault");
    if (ref_fault.cpu.stop != game_fault.cpu.stop || ref_fault.cpu.fault_pc != game_fault.cpu.fault_pc ||
        !ref_fault.cpu.fault || !game_fault.cpu.fault || std::strcmp(ref_fault.cpu.fault, game_fault.cpu.fault)) {
        std::fprintf(stderr, "fault reporting differs\n");
        return 1;
    }
    // The same state after the writes: reads must still agree.
    for (const auto anchor : anchors)
        for (const int width : widths) {
            const auto address = anchor - 1;
            if (read_memory(game, address, width) != gsp_read(&reference.cpu, address, width)) {
                std::fprintf(stderr, "read after writes %08X/%d differs\n", address, width);
                return 1;
            }
        }
    std::printf("%u boundary reads and %u boundary writes matched the reference (%zu anchors); %u fills matched\n",
                reads, writes, anchors.size(), fills_done);
    return 0;
}

// The engine's machine: what the game code (ours, generated from the original source) runs on - the CPU, its memory
// and the board's registers as the game sees them. Written for the engine (T4 of docs/TRANSLATOR.md). The parts of the
// board the engine owns (the picture, the DMA blitter, the input, the sound) are reached through hooks.
#pragma once
#include <functional>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "cpu/gsp.h"
#include "game/execution_state.h"
#include "game/process_frame.h"
#include "game/process_pool.h"
#include "game/object_pool.h"
#include "game/draw_queue.h"
#include "game/palette_state.h"
#include "game/frame_timing.h"
#include "game/fighter_motion.h"
#include "game/drone_state.h"
#include "video/screen.h"
#include "audio/event.h"
#include "audio/gameplay.h"
#include "audio/sound_port.h"

namespace wwf {

namespace machine {
struct Machine;
}

// The build's mode (game/execution.cpp, compiled per player): the reference build with translated
// modules linked keeps the board's legacy paths, the standalone game has none.
namespace game {
bool translated_modules();
std::pair<PresentationWords, unsigned> legacy_presentation_words(const machine::Machine &m,
                                                                 const PresentationContinuation &task);
}

namespace machine {

// bit addresses
constexpr uint32_t kVramEnd = 0x00400000u;   // 512 x 1024 pixels, 8 bits each as the CPU sees them
constexpr uint32_t kRamBase = 0x01000000u, kRamEnd = 0x01400000u;
constexpr uint32_t kCmosBase = 0x01400000u, kCmosEnd = 0x01500000u;
constexpr uint32_t kPic = 0x01600000u, kSound = 0x01680000u, kVmux = 0x01800000u;
constexpr uint32_t kIoBase = 0x01860000u, kIoEnd = 0x01860100u;
constexpr uint32_t kColramBase = 0x01880000u, kColramEnd = 0x01900000u;
constexpr uint32_t kDmaBase = 0x01A00000u, kDmaEnd = 0x01A00100u;
constexpr uint32_t kCmapsel = 0x01A80080u, kSysctrl = 0x01B00000u;
constexpr uint32_t kGspIoBase = 0xC0000000u, kGspIoEnd = 0xC0000200u;
constexpr uint32_t kRomBase = 0xFF000000u;   // the program ROM 0xFF800000.., the extra modules' code below it
constexpr size_t kRomBytes = 0x200000, kRamBytes = (kRamEnd - kRamBase) / 8, kCmosBytes = (kCmosEnd - kCmosBase) / 8;
constexpr int kBitmapW = 512, kBitmapH = 1024, kColors = 32768;
constexpr int kLinesPerFrame = 289;          // the arcade's frame (MAME midwunit)

// One description of the wide picture (presentation only, not the game's state): the draw command as the game
// submitted it before the classic clip, the object's flags word (M_SCRNREL marks a screen-relative sprite: the HUD of
// a match), the layer it came from and whether it is a manual-queue panel (a flash, a fade, the screen's flat fill).
struct WideCommand {
    game::DrawCommand command;
    uint16_t flags = 0;
    bool background = false;
    bool panel = false;
    uint16_t object_id = 0;
};

struct WidePage {
    struct Bar { int x = 0, y = 0, width = 0, height = 0; };
    int game_state = -1;
    bool use_native_picture = false;
    std::array<Bar, 8> bars{};
    unsigned bar_count = 0;
    int top = 0, bottom = 254;
};

struct Machine {
    gsp_t cpu{};
    // The game's own continuation and stack pointer (game/execution_state.h): the standalone player's
    // execution layer owns them; cpu.pc/cpu.r[SP] mirror them for code not rewritten yet.
    game::ExecutionState execution;
    game::ProcessFrame process_frame;
    game::ProcessPool processes;
    game::ObjectPool objects;
    game::DrawQueue draws;
    game::PaletteState palettes;
    game::FrameTiming frame_timing;
    std::array<uint32_t, GSP_ROSTER_COUNT> roster{};
    std::array<game::FighterMotion, game::ProcessPool::special_count> fighter_motions{};
    std::array<game::DroneState, game::ProcessPool::special_count> drones{};
    std::array<std::optional<game::FighterAnimationExit>, game::ProcessPool::special_count> fighter_animation_exits{};
    std::array<uint32_t, game::fighter_animation_exit_symbols.size()> legacy_fighter_animation_exits{};
    game::CameraPositions camera_positions{};
    std::vector<uint8_t> rom, ram, cmos;
    std::vector<uint16_t> fb;       // the bitmap: palette << 8 | color index
    std::vector<uint16_t> colram;   // xRRRRRGGGGGBBBBB
    video::Screen screen;
    bool direct_video = false;

    uint16_t dma[16] = {};          // DMA registers, 0x1A00000 + 16 * i
    uint16_t win_l = 0, win_r = 0, win_t = 0, win_b = 0;  // the DMA window (registers 12/13 by bit 5 of DMA[15])
    uint16_t cmapsel = 0, sysctrl = 0, vmux = 0;
    bool set_io_map(unsigned mode);
    bool bind_trap_vectors(std::string &error);
    uint32_t trap_target(int number);

    // the protection PIC (the power-on self-test reads a serial number)
    int pic_running = 0, pic_bit12 = 0, pic_last_cmd = 0, pic_index = 0;
    uint8_t pic_serial[16] = {}, pic_out = 0;
    // the sound board's side of the port: its reset line, its boot report and its answers
    audio::SoundPort sound;
    audio::GameplayAudio gameplay_audio;

    // the inputs as the board wires them (active high here; the registers read them inverted)
    uint8_t player[4] = {};
    uint16_t coin_bits = 0;
    uint16_t dip = 0xFFFF;          // raw, active low
    bool skip_selftest = true, free_play = true;

    int32_t frame_insns = 110000;   // the CPU's share of a frame (the timing model the reference runs kept)
    uint64_t frames = 0;
    // HCOUNT: the game reads it only as noise (its random numbers: RNDRNG, RNDRNG0, RNDPER and their copies, coin
    // flips for music and speech). On the board it is the dot the beam is at, which follows the CPU's exact timing;
    // here every read takes the next value of a fixed sequence, so the game's randomness does not depend on how many
    // instructions ran (the timing model, native code) - only on the order of the reads (docs/AUDIT.md 4).
    // VCOUNT: the line the beam is at, from the instructions used this frame; vcount_base carries it on while a frame
    // is stretched (the game not done at the display interrupt's line: core_machine.cpp run_frame)
    int32_t vcount_base = 0;
    uint16_t vcount() const
    {
        const int64_t used = static_cast<int64_t>(frame_insns) - cpu.budget + vcount_base;
        return used < 0 ? 0 : static_cast<uint16_t>((used * kLinesPerFrame / frame_insns) % kLinesPerFrame);
    }
    uint32_t hcount_seed = 0x2F6B1D35u;
    uint16_t next_hcount()
    {
        hcount_seed = hcount_seed * 1103515245u + 12345u;
        return static_cast<uint16_t>((hcount_seed >> 16) % 506u);  // 506 dots a line
    }

    // symbols the engine needs (0 if not there)
    std::map<std::string, uint32_t> symbols;  // name -> address (the first one, by address)
    uint32_t intro_lo = 0, intro_hi = 0, errwait_lo = 0, errwait_hi = 0, swset1 = 0;

    // the engine's parts of the board
    void *user = nullptr;
    void (*dma_draw)(void *user, const uint16_t regs[12]) = nullptr;   // DMACTRL written: the queue entry's registers
    // The wide picture's descriptions (presentation only, not the game's state): the arena's draws as the game hands
    // them to the blitter, before the classic frame's clip. wide_begin starts the page's list, wide_draw adds one
    // command, wide_page names the display page being drawn (core_machine.cpp builds the wide picture from them).
    void (*wide_begin)(void *user, int page, WidePage info) = nullptr;
    void (*wide_draw)(void *user, const WideCommand &command) = nullptr;
    int wide_page = 0;
    std::array<std::vector<uint16_t>, 2> wide_before_bars;
    void (*sound_byte)(void *user, int v) = nullptr;                    // a byte for the sound board; -1/-2 reset on/off
    void (*sound_event)(void *user, audio::SoundEvent event) = nullptr;
    void (*vram_read)(void *user, uint32_t pc, uint32_t addr, int bits) = nullptr;

    // ROM image and symbols from prog_dir (rom.bin, symbols.txt: the translator's output). False + error.
    bool init(const std::string &prog_dir, std::string &error);
    uint32_t symbol(const std::string &name) const;
    bool bind_gameplay_audio(std::string &error);
    bool bind_process_pool(std::string &error);
    bool bind_object_pool(std::string &error);
    game::ProcessSlot *process_slot(uint32_t address);
    uint32_t *process_link(uint32_t address);
    void restore_process_pool();
    game::SceneObject *scene_object(uint32_t address);
    game::ObjectLong *object_link(uint32_t address);
    void restore_object_pool();
    bool bind_draw_queue(std::string &error);
    void restore_draw_queue();
    void submit_draw(const game::DrawCommand &command);
    bool bind_palette_state(std::string &error);
    void restore_palette_state();
    bool bind_frame_timing(std::string &error);
    void restore_frame_timing();
    bool bind_roster(std::string &error);
    void restore_roster();
    uint32_t *roster_slot(uint32_t address);
    bool bind_fighter_motion(std::string &error);
    void restore_fighter_motion();
    void restore_fighter_animation_exit(unsigned index);
    game::FighterMotion *fighter_motion(uint32_t address);
    void stop_display_commands();
    void prepare_display_window(uint16_t top, uint16_t bottom);
    void reset_display_output(bool erase);
    void show_display_page(uint16_t start, bool latch_scanline);

    // Feed the legacy byte image in the same eight-byte groups as a single span.
    // Only groups split by a boundary need copying before writing or hashing.
    template<class Write> void visit_game_ram(size_t first, size_t last, Write write) const
    {
        if (first >= last) return;
        using game::ObjectPool;
        using game::ProcessPool;
        using game::ProcessSlot;
        std::array<uint8_t, 8> tail;
        size_t buffered = 0;
        const auto append = [&](const uint8_t *data, size_t size) {
            if (buffered) {
                const auto take = std::min(size, tail.size() - buffered);
                std::memcpy(tail.data() + buffered, data, take);
                buffered += take;
                if (buffered < tail.size()) return;
                write(tail.data(), tail.size());
                buffered = 0;
                data += take;
                size -= take;
            }
            const auto whole = size & ~size_t{7};
            if (whole) write(data, whole);
            buffered = size - whole;
            if (buffered) std::memcpy(tail.data(), data + whole, buffered);
        };
        size_t next = first;
        const auto emit = [&](size_t start, const uint8_t *image, size_t size) {
            const size_t lo = std::max(start, first), hi = std::min(start + size, last);
            if (lo >= hi) return;
            if (next < lo) append(ram.data() + next, lo - next);
            append(image + (lo - start), hi - lo);
            next = hi;
        };
        if (cpu.process_ram_base && first < ProcessPool::head_bytes) {
            const auto image = processes.head_image();
            emit(0, image.data(), image.size());
        }
        if (cpu.object_ram_base)
            emit(ProcessPool::head_bytes, objects.head_data(), ObjectPool::head_bytes);
        if (cpu.frame_timing_base)
            emit(GSP_DISPLAY_PAGE_BITS / 8, frame_timing.page.bytes.data(), frame_timing.page.bytes.size());
        if (cpu.draw_ram_base)
            emit((cpu.draw_cursor_address - kRamBase) / 8, draws.manual_cursor_image.data(),
                 draws.manual_cursor_image.size());
        if (cpu.object_ram_base)
            emit((cpu.object_ram_base - kRamBase) / 8, objects.data(), ObjectPool::bytes);
        if (cpu.draw_ram_base)
            emit((cpu.draw_ram_base - kRamBase) / 8, draws.data(), game::DrawQueue::byte_size);
        if (cpu.frame_timing_base) {
            const auto start = (cpu.frame_timing_base - kRamBase) / 8;
            emit(start, frame_timing.data(), game::FrameTiming::bytes);
            emit(start + GSP_ROLLING_FRAME_BITS / 8, frame_timing.rolling.bytes.data(),
                 frame_timing.rolling.bytes.size());
        }
        if (cpu.palette_ram_base)
            emit((cpu.palette_ram_base - kRamBase) / 8, palettes.data(), game::PaletteState::bytes);
        const auto pool_start = (cpu.process_ram_base - kRamBase) / 8;
        if (cpu.process_ram_base && last > pool_start) {
            const auto offset = first > pool_start ? static_cast<uint32_t>((first - pool_start) * 8) : 0;
            for (auto index = ProcessPool::index_at(offset); index < ProcessPool::count; ++index) {
                const size_t start = pool_start + ProcessPool::offset_of(index) / 8;
                if (start >= last) break;
                if (start + ProcessSlot::bytes > first) {
                    const auto image = processes.slots[index].image();
                    emit(start, image.data(), image.size());
                }
                if (cpu.camera_ram_base && index >= ProcessPool::normal_count) {
                    const auto &motion = fighter_motions[index - ProcessPool::normal_count];
                    emit(start + ProcessSlot::bytes, reinterpret_cast<const uint8_t *>(&motion), game::FighterMotion::image_bytes);
                    const auto &drone = drones[index - ProcessPool::normal_count];
                    emit(start + GSP_DRONE_STATE_OFFSET / 8, reinterpret_cast<const uint8_t *>(&drone), sizeof drone);
                }
                if (index < ProcessPool::normal_count) {
                    const auto &taunt = processes.slots[index].round_taunt_word.bytes;
                    emit(start + GSP_PROCESS_TAUNT_WORD_BITS / 8, taunt.data(), taunt.size());
                }
            }
        }
        if (cpu.roster_ram_base)
            emit((cpu.roster_ram_base - kRamBase) / 8, reinterpret_cast<const uint8_t *>(roster.data()),
                 GSP_ROSTER_BITS / 8);
        if (cpu.camera_ram_base)
            emit((cpu.camera_ram_base - kRamBase) / 8, reinterpret_cast<const uint8_t *>(&camera_positions),
                 sizeof camera_positions);
        const auto audio_start = (cpu.audio_ram_base - kRamBase) / 8;
        if (cpu.audio_ram_base && first < audio_start + audio::GameplayAudio::bytes && last > audio_start) {
            const auto image = gameplay_audio.image(cpu.audio_ram_base);
            emit(audio_start, image.data(), image.size());
        }
        if (next < last) append(ram.data() + next, last - next);
        if (buffered) write(tail.data(), buffered);
    }
    // Keep the historical RAM image for snapshots and full-state hashes. Eight-byte
    // boundaries also preserve the hash's word grouping without copying the RAM.
    template<class Write> void visit_snapshot_ram(Write write) const
    {
        struct Word { size_t offset; uint32_t value; };
        constexpr auto words_per_slot = 2 + game::ProcessSlot::attract_depth + game::PresentationWords{}.size();
        std::array<Word, 4 + words_per_slot * game::ProcessPool::count> returns;
        unsigned count = 0;
        if (const auto &wipe = process_frame.transition) {
            const auto offset = (wipe->wait_slot - kRamBase) / 8;
            for (unsigned i = 0; i < wipe->return_words(); ++i)
                returns[count++] = {offset + 4 * i, wipe->original_returns[i]};
        }
        if (process_frame.owns_queue())
            returns[count++] = {(process_frame.return_slot - kRamBase) / 8, process_frame.legacy_return};
        if (cpu.process_ram_base) {
            if (std::getenv("WWF_SNAPSHOT_TRACE"))
                std::fprintf(stderr, "frame phase %d owns %d return_slot %08X legacy_return %08X\n",
                             int(process_frame.phase), process_frame.owns_queue() ? 1 : 0,
                             process_frame.return_slot, process_frame.legacy_return);
            if (std::getenv("WWF_SNAPSHOT_TRACE"))
                if (const auto &wipe = process_frame.transition)
                    std::fprintf(stderr, "transition caller %d stage %d wait %08X returns %08X %08X %08X\n",
                                 int(wipe->caller), int(wipe->stage), wipe->wait_slot, wipe->original_returns[0],
                                 wipe->original_returns[1], wipe->original_returns[2]);
            if (std::getenv("WWF_SNAPSHOT_TRACE"))
                for (unsigned i = 0; i < game::ProcessPool::count; ++i) {
                    const auto &s = processes.slots[i];
                    const auto *nested = s.presentation ? std::get_if<game::NestedScreenContinuation>(&*s.presentation) : nullptr;
                    const auto pres_stack = s.presentation ? (nested ? nested->stack : s.context.stack) : 0u;
                    const auto attract_stack = s.attract_count ? s.attract_returns[0].stack : 0u;
                    std::fprintf(stderr, "slot %u stack %08X wake %08X flow %d wait %d pres %d slide %d crowd %d attract %u flowstack %08X waitstack %08X presstack %08X attstack %08X\n", i,
                                 s.context.stack, s.context.wake, s.match_flow ? 1 : 0, s.button_wait ? 1 : 0,
                                 s.presentation ? 1 : 0, s.round_slide ? 1 : 0, s.crowd_continuation ? 1 : 0,
                                 s.attract_count, s.match_flow ? s.match_flow->stack : 0u, s.button_wait ? s.button_wait->stack : 0u,
                                 pres_stack, attract_stack);
                }
            const auto camera_return = game::legacy_crowd_return(game::CrowdExit::camera_flash);
            const auto crowd_return = game::legacy_crowd_return(game::CrowdExit::crowd_flash);
            uint32_t animation_wake = 0;
            if (!wwf::game::translated_modules()) {
                const auto it = symbols.find("PROGRESS::ANIM_CROWD.wake");
                if (it != symbols.end()) animation_wake = it->second;
            }
            // Recreate the board's stack words for snapshots. The scheduler uses the task's typed continuation.
            for (unsigned index = 0; index < game::ProcessPool::count; ++index) {
                const auto &slot = processes.slots[index];
                if (const auto &flow = slot.match_flow; flow && !(flow->stack & 31) &&
                    flow->stack >= kRamBase && flow->stack <= kRamEnd - 32)
                    returns[count++] = {(flow->stack - kRamBase) / 8, game::legacy_match_flow_return(flow->exit)};
                if (const auto &wait = slot.button_wait; wait && !(wait->stack & 31) &&
                    wait->stack >= kRamBase && wait->stack <= kRamEnd - 32)
                    returns[count++] = {(wait->stack - kRamBase) / 8, game::legacy_button_wait_return(wait->exit)};
                for (unsigned i = 0; i < slot.attract_count; ++i) {
                    const auto &screen = slot.attract_returns[i];
                    if (!(screen.stack & 31) && screen.stack >= kRamBase && screen.stack <= kRamEnd - 32)
                        returns[count++] = {(screen.stack - kRamBase) / 8, game::legacy_attract_return(screen.exit)};
                }
                if (slot.presentation) {
                    const auto [words, size] = wwf::game::legacy_presentation_words(*this, *slot.presentation);
                    const auto *nested = std::get_if<game::NestedScreenContinuation>(&*slot.presentation);
                    const auto stack = nested ? nested->stack : slot.context.stack;
                    if ((stack & 31) || stack < kRamBase || stack > kRamEnd - size * 32) continue;
                    auto offset = (stack - kRamBase) / 8;
                    for (unsigned i = 0; i < size; ++i, offset += 4)
                        returns[count++] = {offset, words[i]};
                    continue;
                }
                if (const auto &slide = slot.round_slide) {
                    const auto stack = slot.context.stack;
                    if ((stack & 31) || stack < kRamBase || stack > kRamEnd - 64) continue;
                    const auto offset = (stack - kRamBase) / 8;
                    returns[count++] = {offset, slide->ticks};
                    returns[count++] = {offset + 4, game::legacy_round_slide_return(slide->exit)};
                    continue;
                }
                if (!slot.crowd_continuation) {
                    // The two direct arena tracks sleep at their C++ entry identities. The board
                    // wakes in ANIM_CROWD with the same return address on its process stack.
                    if (!animation_wake || (slot.context.wake != camera_return && slot.context.wake != crowd_return))
                        continue;
                    const auto stack = slot.context.stack;
                    if ((stack & 31) || stack < kRamBase + 32 || stack > kRamEnd) continue;
                    const auto header = (cpu.process_ram_base + game::ProcessPool::offset_of(index) - kRamBase) / 8;
                    returns[count++] = {header + game::ProcessSlot::stack_offset, stack - 32};
                    returns[count++] = {header + game::ProcessSlot::wake_offset, animation_wake};
                    returns[count++] = {(stack - 32 - kRamBase) / 8, slot.context.wake};
                    continue;
                }
                const auto &pending = *slot.crowd_continuation;
                const unsigned words = (pending.exit == game::CrowdExit::wind_pause ? 0u : 1u) +
                                       (pending.argument ? 1u : 0u);
                if ((slot.context.stack & 31) || slot.context.stack < kRamBase ||
                    slot.context.stack > kRamEnd - words * 32) continue;
                auto offset = (slot.context.stack - kRamBase) / 8;
                if (pending.exit != game::CrowdExit::wind_pause) {
                    returns[count++] = {offset, game::legacy_crowd_return(pending.exit)};
                    offset += 4;
                }
                if (pending.argument) returns[count++] = {offset, *pending.argument};
            }
        }
        std::sort(returns.begin(), returns.begin() + count, [](const Word &a, const Word &b) { return a.offset < b.offset; });
        if (std::getenv("WWF_SNAPSHOT_TRACE"))
            for (unsigned i = 0; i < count; ++i)
                std::fprintf(stderr, "return offset %zu value %08X\n", returns[i].offset, returns[i].value);

        size_t copied = 0;
        for (unsigned i = 0; i < count;) {
            const size_t base = returns[i].offset & ~size_t(7);
            uint8_t word[8];
            visit_game_ram(base, base + sizeof word, [&](const void *bytes, size_t n) { std::memcpy(word, bytes, n); });
            do {
                const Word entry = returns[i++];
                for (unsigned byte = 0; byte < 4; ++byte)
                    word[entry.offset - base + byte] = static_cast<uint8_t>(entry.value >> (8 * byte));
            } while (i < count && returns[i].offset < base + sizeof word);
            visit_game_ram(copied, base, write);
            write(word, sizeof word);
            copied = base + sizeof word;
        }
        visit_game_ram(copied, ram.size(), write);
    }
    // `extra`: the caller's own state, after the machine's
    bool save_state(const std::string &path, const std::string &extra = {}) const;
    bool load_state(const std::string &path, std::string *extra = nullptr,
                    const std::function<bool(const std::string &)> &validate = {});
    void project_presentation_taunt_word(uint32_t owner, uint32_t stack, const game::PresentationContinuation &task);

    uint16_t read16(uint32_t a);
    void write16(uint32_t a, uint16_t v);
    bool try_send_sound_command(uint32_t output, uint32_t status, uint16_t command);
    bool try_reset_sound(uint32_t control);
    bool try_send_boot_pulse(uint32_t output, uint8_t byte);
    uint16_t &pixel(int x, int y) { return fb[static_cast<size_t>(y & (kBitmapH - 1)) * kBitmapW + (x & (kBitmapW - 1))]; }

private:
    std::pair<game::PresentationWords, unsigned> legacy_presentation_words(const game::PresentationContinuation &task) const;
    void reset_sound_line(bool held, bool direct);
    void enable_pic(bool enabled);
    std::array<uint32_t, 32> trap_targets_{};
};

inline Machine *machine_of(gsp_t *c) { return reinterpret_cast<Machine *>(c->hw); }

// Outside work RAM: the program ROM, CMOS, VRAM, the image ROM and the board's registers. The
// reference's gsp_read/gsp_write reach these here; the game has its own copy in game/io_access.cpp.
uint32_t io_read(Machine &m, gsp_t *c, uint32_t addr, int bits);
void io_write(Machine &m, gsp_t *c, uint32_t addr, int bits, uint32_t value);

}  // namespace machine
}  // namespace wwf

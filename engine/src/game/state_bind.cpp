// The game's own state setup (game/state_bind.h): a copy of the machine's boot sequence without the
// CPU. The reference's Machine::init keeps the original for the translated code; the standalone
// player uses these functions, so its front-end names no Machine method.
#include "game/state_bind.h"

#include "game/state_access.h"
#include "game/vector_table.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

namespace wwf::game {

namespace {

void restore_process_pool(machine::Machine &m);
void restore_object_pool(machine::Machine &m);
void restore_draw_queue(machine::Machine &m);
void restore_palette_state(machine::Machine &m);
void restore_frame_timing(machine::Machine &m);
void restore_roster(machine::Machine &m);
void restore_fighter_motion(machine::Machine &m);

constexpr size_t sound_padding = 4;  // a legacy field can straddle either edge
using GameplayAudio = audio::GameplayAudio;

bool bind_gameplay_audio(machine::Machine &m, std::string &error)
{
    if (m.cpu.audio_ram_base) return true;
    const auto base = symbol(m, "chan1ram");
    if (base < machine::kRamBase + sound_padding * 8 ||
        base > machine::kRamEnd - (GameplayAudio::bytes + sound_padding) * 8 || (base & 15u)) {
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
            if (symbol(m, name + suffix) == expected) continue;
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
        if (symbol(m, name) == base + offset * 8) continue;
        error = std::string("invalid commentary RAM layout: ") + name;
        return false;
    }
    m.cpu.audio_ram_base = base;
    m.gameplay_audio.restore(base, m.ram.data() + (base - machine::kRamBase) / 8);
    return true;
}

bool bind_process_pool(machine::Machine &m, std::string &error)
{
    if (m.cpu.process_ram_base) return true;
    const auto base = symbol(m, "PRCSTR");
    if (symbol(m, "ACTIVE") != machine::kRamBase || symbol(m, "FREE") != machine::kRamBase + 32 ||
        symbol(m, "SFREE") != machine::kRamBase + 64 ||
        base < machine::kRamBase + GSP_PROCESS_HEADS_BITS + 32 ||
        base > machine::kRamEnd - ProcessPool::normal_bits - ProcessPool::special_bits - 32 || (base & 63u) ||
        symbol(m, "SPRCSTR") != base + ProcessPool::normal_bits) {
        error = "invalid process pool RAM layout";
        return false;
    }
    m.cpu.process_ram_base = base;
    restore_process_pool(m);
    return true;
}

void restore_process_pool(machine::Machine &m)
{
    if (!m.cpu.process_ram_base) return;
    m.processes.restore_heads(m.ram.data());
    const auto base = (m.cpu.process_ram_base - machine::kRamBase) / 8;
    for (unsigned i = 0; i < m.processes.slots.size(); ++i) {
        auto &slot = m.processes.slots[i];
        const auto *image = m.ram.data() + base + ProcessPool::offset_of(i) / 8;
        slot.clear_continuations();
        slot.restore(image);
        if (i < ProcessPool::normal_count)
            std::copy_n(image + GSP_PROCESS_TAUNT_WORD_BITS / 8, slot.round_taunt_word.bytes.size(),
                        slot.round_taunt_word.bytes.begin());
    }
}

bool bind_object_pool(machine::Machine &m, std::string &error)
{
    if (m.cpu.object_ram_base) return true;
    const auto start = symbol(m, "OBJSTR"), end = symbol(m, "dmaq0");
    constexpr auto heads = machine::kRamBase + GSP_PROCESS_HEADS_BITS;
    if (symbol(m, "OBJLST") != heads + ObjectPool::foreground * 32 ||
        symbol(m, "OFREE") != heads + ObjectPool::free * 32 ||
        symbol(m, "BAKLST") != heads + ObjectPool::background * 32 ||
        start < machine::kRamBase + GSP_LIST_HEADS_BITS + 32 || (start & 15) ||
        end != start + GSP_OBJECT_POOL_BITS || end + 32 > symbol(m, "PRCSTR")) {
        error = "invalid scene object RAM layout";
        return false;
    }
    m.cpu.object_ram_base = start;
    restore_object_pool(m);
    return true;
}

void restore_object_pool(machine::Machine &m)
{
    if (!m.cpu.object_ram_base) return;
    std::copy_n(m.ram.data() + ProcessPool::head_bytes, ObjectPool::head_bytes, m.objects.head_data());
    std::copy_n(m.ram.data() + (m.cpu.object_ram_base - machine::kRamBase) / 8, ObjectPool::bytes, m.objects.data());
}

bool bind_draw_queue(machine::Machine &m, std::string &error)
{
    if (m.cpu.draw_ram_base) return true;
    const auto cursor = symbol(m, "DMAQCUR"), first = symbol(m, "dmaq0"), top = symbol(m, "DMAQ");
    if (!cursor || cursor + 32 != symbol(m, "OBJSTR") ||
        first != symbol(m, "OBJSTR") + GSP_OBJECT_POOL_BITS ||
        top != first + DrawQueue::frame_capacity * DrawCommand::bits ||
        symbol(m, "gndstat") != first + GSP_DRAW_QUEUE_BITS ||
        first + GSP_DRAW_QUEUE_BITS > symbol(m, "PRCSTR")) {
        error = "invalid display queue RAM layout";
        return false;
    }
    m.cpu.draw_cursor_address = cursor;
    m.cpu.draw_ram_base = first;
    restore_draw_queue(m);
    return true;
}

void restore_draw_queue(machine::Machine &m)
{
    if (!m.cpu.draw_ram_base) return;
    std::copy_n(m.ram.data() + (m.cpu.draw_ram_base - machine::kRamBase) / 8, DrawQueue::byte_size, m.draws.data());
    std::copy_n(m.ram.data() + (m.cpu.draw_cursor_address - machine::kRamBase) / 8,
                m.draws.manual_cursor_image.size(), m.draws.manual_cursor_image.data());
    const auto top = m.cpu.draw_ram_base + DrawQueue::frame_capacity * DrawCommand::bits;
    const auto consumed = top - m.cpu.r[GSP_B(14)];
    const auto pending = m.cpu.r[GSP_B(13)] + 1u;
    m.draws.active = m.cpu.r[GSP_B(12)] == eq::sys::DMAREGS && consumed % DrawCommand::bits == 0 &&
                     consumed <= top - m.cpu.draw_ram_base &&
                     pending <= DrawQueue::frame_capacity - consumed / DrawCommand::bits;
    if (m.draws.active) {
        m.draws.next = consumed / DrawCommand::bits;
        m.draws.submitted = m.draws.next + pending;
    }
}

bool bind_palette_state(machine::Machine &m, std::string &error)
{
    if (m.cpu.palette_ram_base) return true;
    const auto start = symbol(m, "PALRAM");
    if (!start || (start & 15) || start <= symbol(m, "gndstat") ||
        symbol(m, "PALTRAM") != start + PaletteState::banks * eq::sys::PALRSIZ ||
        symbol(m, "FADERAM") != start + GSP_PALETTE_RAM_BITS ||
        start + GSP_PALETTE_RAM_BITS >= symbol(m, "PRCSTR")) {
        error = "invalid palette RAM layout";
        return false;
    }
    m.cpu.palette_ram_base = start;
    restore_palette_state(m);
    return true;
}

void restore_palette_state(machine::Machine &m)
{
    if (!m.cpu.palette_ram_base) return;
    std::copy_n(m.ram.data() + (m.cpu.palette_ram_base - machine::kRamBase) / 8, PaletteState::bytes, m.palettes.data());
}

bool bind_frame_timing(machine::Machine &m, std::string &error)
{
    if (m.cpu.frame_timing_base) return true;
    constexpr auto first = machine::kRamBase + GSP_FRAME_TIMING_OFFSET;
    constexpr const char *words[] = {"IRQSKYE", "dpageflip", "dirqtimer", "dirqcnt", "dirqdraw"};
    static_assert(std::size(words) == FrameTiming::count);
    for (unsigned i = 0; i < std::size(words); ++i) {
        if (symbol(m, words[i]) != first + i * 16) {
            error = "invalid frame timing word: " + std::string(words[i]);
            return false;
        }
    }
    if (symbol(m, "dpage") != machine::kRamBase + GSP_DISPLAY_PAGE_BITS ||
        symbol(m, "ROLLING_COUNT") != first + GSP_ROLLING_FRAME_BITS ||
        first + GSP_ROLLING_FRAME_BITS + 16 > symbol(m, "PALRAM")) {
        error = "invalid display page or frame counter layout";
        return false;
    }
    m.cpu.frame_timing_base = first;
    restore_frame_timing(m);
    return true;
}

void restore_frame_timing(machine::Machine &m)
{
    if (!m.cpu.frame_timing_base) return;
    const auto start = (m.cpu.frame_timing_base - machine::kRamBase) / 8;
    std::copy_n(m.ram.data() + start, FrameTiming::bytes, m.frame_timing.data());
    std::copy_n(m.ram.data() + GSP_DISPLAY_PAGE_BITS / 8, 2, m.frame_timing.page.bytes.data());
    std::copy_n(m.ram.data() + start + GSP_ROLLING_FRAME_BITS / 8, 2, m.frame_timing.rolling.bytes.data());
}

bool bind_roster(machine::Machine &m, std::string &error)
{
    if (m.cpu.roster_ram_base) return true;
    const auto start = symbol(m, "process_ptrs");
    if (start < m.cpu.process_ram_base + GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_SPECIAL_BITS ||
        start < machine::kRamBase || start > machine::kRamEnd - GSP_ROSTER_BITS || (start & 31) ||
        start + GSP_ROSTER_BITS != symbol(m, "wres0_objs")) {
        error = "invalid active wrestler roster layout";
        return false;
    }
    m.cpu.roster_ram_base = start;
    restore_roster(m);
    return true;
}

void restore_roster(machine::Machine &m)
{
    if (m.cpu.roster_ram_base)
        std::memcpy(m.roster.data(), m.ram.data() + (m.cpu.roster_ram_base - machine::kRamBase) / 8,
                    GSP_ROSTER_BITS / 8);
}

bool bind_fighter_motion(machine::Machine &m, std::string &error)
{
    if (m.cpu.camera_ram_base) return true;
    const auto base = symbol(m, "fudge_x");
    constexpr auto stride = CameraPositions::entries * 32;
    if (!m.cpu.process_ram_base || !m.cpu.roster_ram_base ||
        base < m.cpu.roster_ram_base + GSP_ROSTER_BITS || base > machine::kRamEnd - GSP_CAMERA_POS_BITS ||
        (base & 15) || symbol(m, "fudge_y") != base + stride || symbol(m, "fudge_z") != base + 2 * stride ||
        symbol(m, "wrestler_x") != base + 32 || symbol(m, "wrestler_y") != base + stride + 32 ||
        symbol(m, "wrestler_z") != base + 2 * stride + 32 || symbol(m, "match_time") != base + GSP_CAMERA_POS_BITS) {
        error = "invalid wrestler motion or camera position layout";
        return false;
    }
    m.cpu.camera_ram_base = base;
    restore_fighter_motion(m);
    return true;
}

void restore_fighter_motion(machine::Machine &m)
{
    if (!m.cpu.camera_ram_base) return;
    const auto special = m.cpu.process_ram_base + GSP_PROCESS_NORMAL_BITS;
    for (size_t index = 0; index < m.fighter_motions.size(); ++index) {
        const auto offset = special - machine::kRamBase + index * GSP_PROCESS_SPECIAL_STRIDE + GSP_PROCESS_HEADER_BITS;
        std::memcpy(&m.fighter_motions[index], m.ram.data() + offset / 8, FighterMotion::image_bytes);
        const auto drone_offset = offset - GSP_PROCESS_HEADER_BITS + GSP_DRONE_STATE_OFFSET;
        std::memcpy(&m.drones[index], m.ram.data() + drone_offset / 8, sizeof(DroneState));
        restore_fighter_animation_exit(m, static_cast<unsigned>(index));
    }
    std::memcpy(&m.camera_positions, m.ram.data() + (m.cpu.camera_ram_base - machine::kRamBase) / 8,
                sizeof m.camera_positions);
}

}  // namespace

bool initialize_state(machine::Machine &m, const std::string &prog_dir, std::string &error)
{
    {
        std::ifstream f(prog_dir + "/rom.bin", std::ios::binary | std::ios::ate);
        m.rom.clear();
        if (f) {
            m.rom.resize(static_cast<size_t>(f.tellg()));
            f.seekg(0);
            if (!f.read(reinterpret_cast<char *>(m.rom.data()), static_cast<std::streamsize>(m.rom.size())))
                m.rom.clear();
        }
        if (m.rom.size() != machine::kRomBytes) {
            error = prog_dir + "/rom.bin: missing or not " + std::to_string(machine::kRomBytes) + " bytes";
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
            m.symbols.emplace(name, static_cast<uint32_t>(std::stoul(a, nullptr, 16)));  // the first one stays
        }
        if (m.symbols.empty()) {
            error = prog_dir + "/symbols.txt: missing";
            return false;
        }
    }
    m.ram.assign(machine::kRamBytes, 0);
    m.cpu.audio_ram_base = 0;
    m.cpu.process_ram_base = 0;
    m.cpu.object_ram_base = 0;
    m.cpu.draw_ram_base = 0;
    m.cpu.draw_cursor_address = 0;
    m.cpu.palette_ram_base = 0;
    m.cpu.frame_timing_base = 0;
    m.cpu.roster_ram_base = 0;
    m.cpu.camera_ram_base = 0;
    m.gameplay_audio = {};
    m.processes = {};
    m.objects = {};
    m.draws = {};
    m.palettes = {};
    m.frame_timing = {};
    m.roster = {};
    m.fighter_motions = {};
    m.drones = {};
    m.fighter_animation_exits = {};
    for (size_t i = 0; i < m.legacy_fighter_animation_exits.size(); ++i)
        m.legacy_fighter_animation_exits[i] = symbol(m, fighter_animation_exit_symbols[i]);
    m.camera_positions = {};
    m.cmos.assign(machine::kCmosBytes + 16, 0);
    m.fb.assign(static_cast<size_t>(machine::kBitmapW) * machine::kBitmapH, 0);
    m.colram.assign(machine::kColors, 0);
    m.screen = {{m.fb.data(), machine::kBitmapW, machine::kBitmapH}, m.colram.data(), 0};
    m.direct_video = false;
    m.cpu.hw = reinterpret_cast<gsp_hw *>(&m);
    game_ram_bytes = m.ram.data();
    // The PIC's serial data, decoding to game 430 (WrestleMania) and serial number 123456 by DIAG.ASM _read_pic_data:
    // bytes 0-2 = 130 * 581 + 15732, 3-6 = 464 * 4223 + 7463513, 7-9 = 352 * 7117 + 127984.
    const uint32_t a = 130u * 581u + 15732u, b = 464u * 4223u + 7463513u, x = 352u * 7117u + 127984u;
    for (int i = 0; i < 3; i++) m.pic_serial[i] = static_cast<uint8_t>(a >> (8 * i));
    for (int i = 0; i < 4; i++) m.pic_serial[3 + i] = static_cast<uint8_t>(b >> (8 * i));
    for (int i = 0; i < 3; i++) m.pic_serial[7 + i] = static_cast<uint8_t>(x >> (8 * i));
    return true;
}

bool bind_state(machine::Machine &m, std::string &error)
{
    return bind_gameplay_audio(m, error) && bind_process_pool(m, error) && bind_object_pool(m, error) &&
           bind_draw_queue(m, error) && bind_palette_state(m, error) && bind_frame_timing(m, error) &&
           bind_roster(m, error) && bind_fighter_motion(m, error);
}

void restore_state(machine::Machine &m)
{
    restore_process_pool(m);
    restore_object_pool(m);
    restore_draw_queue(m);
    restore_palette_state(m);
    restore_frame_timing(m);
    restore_roster(m);
    restore_fighter_motion(m);
}

void reset_processor(machine::Machine &m)
{
    gsp_t &c = m.cpu;
    gsp_hw *hw = c.hw;
    const auto audio_ram_base = c.audio_ram_base;
    const auto process_ram_base = c.process_ram_base;
    const auto object_ram_base = c.object_ram_base;
    const auto draw_ram_base = c.draw_ram_base;
    const auto draw_cursor_address = c.draw_cursor_address;
    const auto palette_ram_base = c.palette_ram_base;
    const auto frame_timing_base = c.frame_timing_base;
    const auto roster_ram_base = c.roster_ram_base;
    const auto camera_ram_base = c.camera_ram_base;
    auto *trace = c.trace;
    void *trace_user = c.trace_user;
    auto *profile = c.block_profile;
    auto *call_profile = c.call_profile;
    std::memset(&c, 0, sizeof c);
    c.hw = hw;
    c.audio_ram_base = audio_ram_base;
    c.process_ram_base = process_ram_base;
    c.object_ram_base = object_ram_base;
    c.draw_ram_base = draw_ram_base;
    c.draw_cursor_address = draw_cursor_address;
    c.palette_ram_base = palette_ram_base;
    c.frame_timing_base = frame_timing_base;
    c.roster_ram_base = roster_ram_base;
    c.camera_ram_base = camera_ram_base;
    c.trace = trace;
    c.trace_user = trace_user;
    c.block_profile = profile;
    c.call_profile = call_profile;
    c.fs[0] = c.fs[1] = 32;
    set_program_counter(&c, trap_target(m, 0));
    sync_execution_state(m);
}

}  // namespace wwf::game

#include "game/sound_tick.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <cstdio>

namespace {
using namespace wwf;
using namespace wwf::game;
using wwf::audio::ChannelField;

void record(void *user, audio::SoundEvent event)
{
    if (event.kind == audio::SoundEvent::command_word)
        static_cast<std::vector<uint16_t> *>(user)->push_back(static_cast<uint16_t>(event.value));
}

bool prepare(machine::Machine &m, std::vector<uint16_t> &commands, std::string &error)
{
    if (!m.init("../../xlat", error)) return false;
    game_ram_bytes = m.ram.data();
    m.cpu.r[SP] = eq::sys::STCKST;
    gsp_set_st(&m.cpu, 0x30);
    m.cpu.trace = nullptr;
    m.sound_event = record;
    m.user = &commands;
    wr_long(&m.cpu, m.symbol("_sound_addr"), eq::sys::SOUND);
    wr_long(&m.cpu, m.symbol("_soundirq_addr"), eq::sys::SOUNDIRQ);
    const SymbolLookup lookup = [&](const char *symbol) { return m.symbol(symbol); };
    bind_sound_tick({lookup, error});
    return error.empty();
}

bool quiet_tick(machine::Machine &m)
{
    auto &c = m.cpu;
    game_ram_bytes = m.ram.data();
    return advance_sound_tick(&c) && !c.stop && !c.traps && !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls;
}

void queue(machine::Machine &m, unsigned track, uint32_t cursor)
{
    auto &channels = m.gameplay_audio.channels;
    channels.write(track, ChannelField::priority, 12);
    channels.write(track, ChannelField::duration, 1);
    channels.write(track, ChannelField::script, cursor);
}

bool finished(machine::Machine &m, unsigned track)
{
    const auto &channels = m.gameplay_audio.channels;
    return !channels.read(track, ChannelField::script) && !channels.read(track, ChannelField::duration) &&
           !channels.read(track, ChannelField::priority);
}

bool check_supported(unsigned track, std::string &error)
{
    std::vector<uint16_t> commands;
    machine::Machine original;
    if (!prepare(original, commands, error)) return false;
    const auto script = original.symbol("SPRCSTR") + 128;
    const auto table = original.symbol("tune_commands");
    std::fill_n(original.rom.begin() + (table - machine::kRomBase) / 8, 20, 0);
    wr_word(&original.cpu, script - 48, 3);
    // A selector byte of 3 would itself become the nearest end marker.
    wr_word(&original.cpu, script - 24, track < 2 ? track + 1 : 4);
    wr_word(&original.cpu, script, 0x1201);
    wr_word(&original.cpu, script + 16, 0x3505);
    gsp_wr(&original.cpu, script + 32, 8, 0x4b);
    wr_word(&original.cpu, script + 40, 0x0204);
    wr_word(&original.cpu, script + 56, 0x0302);
    wr_word(&original.cpu, script + 72, 0x6701);
    queue(original, track, script);
    const std::vector<uint16_t> expected{0x12, uint16_t(track < 2 ? 0x35 : 0x4b)};
    if (!quiet_tick(original) || commands != expected ||
        original.gameplay_audio.channels.read(track, ChannelField::script) != script + 56) return false;

    constexpr char path[] = "standalone_tune.state";
    if (!original.save_state(path)) return false;
    machine::Machine restored;
    if (!prepare(restored, commands, error) || !restored.load_state(path)) return false;
    std::remove(path);
    if (!quiet_tick(restored) || finished(restored, track) || commands != expected) return false;
    return quiet_tick(restored) && finished(restored, track) && commands == expected &&
           gsp_rd(&restored.cpu, script + 72, 16) == 3;
}
} // namespace

int main()
{
    if (gsp_nmodules != 0) return 2;
    std::string error;
    for (unsigned track = 0; track < audio::Channels::count; ++track) {
        if (!check_supported(track, error)) {
            std::fprintf(stderr, "Standalone tune or restored audio channel %u differs: %s\n", track, error.c_str());
            return 1;
        }
    }

    std::vector<uint16_t> commands;
    machine::Machine board;
    if (!prepare(board, commands, error)) return 2;
    const auto script = board.symbol("SPRCSTR") + 128;
    for (auto opcode : {0u, 6u, 7u, 114u, 255u}) {
        wr_word(&board.cpu, script, 0x1201);
        wr_word(&board.cpu, script + 16, opcode);
        commands.clear();
        queue(board, 0, script);
        if (!quiet_tick(board) || !finished(board, 0) || commands != std::vector<uint16_t>{0x12}) {
            std::fprintf(stderr, "Standalone tune accepted an out-of-table opcode %u\n", opcode);
            return 1;
        }
    }
    commands.clear();
    for (auto cursor : {machine::kRamEnd, 0xffffffffu}) {
        queue(board, 0, cursor);
        if (!quiet_tick(board) || !finished(board, 0) || !commands.empty()) return 1;
    }
    wr_word(&board.cpu, machine::kRamBase + 384, 5);
    queue(board, 0, machine::kRamBase + 384);
    if (!quiet_tick(board) || !finished(board, 0) || !commands.empty()) return 1;
    std::puts("Four standalone tunes resumed; five unknown opcodes and three invalid cursors stopped without CPU");
    return 0;
}

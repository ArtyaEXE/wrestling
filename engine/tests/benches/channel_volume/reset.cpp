#include "../cmos_fixture.h"
#include "../machine_compare.h"
#include "../screen_process.h"
#include "audio/player.h"
#include "game/sound_port.h"
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace wwf::game {
bool register_channel_volume(const SymbolLookup &sym, std::string &error);
}

namespace {
using namespace wwf;
using namespace wwf::game;
using audio::SoundEvent;
namespace P = eq::mproc;

struct Output {
    std::vector<int> bytes;
    std::vector<SoundEvent::Kind> kinds;

    void add(SoundEvent event)
    {
        kinds.push_back(event.kind);
        event.write_port_bytes([&](int byte) { bytes.push_back(byte); });
    }
};

void capture(machine::Machine &m, Output &output)
{
    m.user = &output;
    m.sound_byte = [](void *user, int value) {
        static_cast<Output *>(user)->add({SoundEvent::port_byte, value});
    };
    m.sound_event = [](void *user, SoundEvent event) { static_cast<Output *>(user)->add(event); };
}

bool same_port(const audio::SoundPort &a, const audio::SoundPort &b)
{
    return a.have_high == b.have_high && a.boot_pending == b.boot_pending && a.reset_held == b.reset_held &&
        a.high == b.high && a.reply_count == b.reply_count &&
        std::equal(std::begin(a.replies), std::end(a.replies), std::begin(b.replies));
}

int check_reset_routines()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto ram = a.ram;
    const auto cmos = a.cmos;
    unsigned cases = 0;
    for (unsigned map = 0; map < 5; ++map) for (bool nested : {false, true})
        for (auto volume : {0u, 28u, 255u, 256u}) {
            uint32_t entries[2] = {a.symbol(nested ? "QSNDRST" : "qsndrst_proc"),
                                   b.symbol(nested ? "QSNDRST" : "qsndrst_proc")};
            for (auto *m : {&a, &b}) {
                m->ram = ram;
                m->cmos = cmos;
                m->sound = {};
                m->sound.write_command(999);
                m->pic_running = m->pic_bit12 = m->pic_index = 0;
                m->pic_last_cmd = -1;
                game_ram_bytes = m->ram.data();
                if (!m->set_io_map(map)) return 2;
                auto &c = m->cpu;
                gsp_set_st(&c, 0xf0000030);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x912d0000u + i;
                c.r[SP] = eq::sys::STCKST;
                c.r[A12] = m->symbol("PRCSTR") + P::PRCSIZ;
                c.r[A13] = m->symbol("PRCSTR");
                if (nested) push_process_return(&c, kGspBack);
                cabinet_fixture::adjustment(&c, eq::audit::ADJVOLUME, volume);
            }
            for (unsigned phase = 0; phase < 3; ++phase) {
                Output events[2];
                for (auto *m : {&a, &b}) {
                    const unsigned side = m == &b;
                    auto lookup = [&](const char *name) { return m->symbol(name); };
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    capture(*m, events[side]);
                    if (side && (!register_channel_volume(lookup, error) || !register_sound_port(lookup, error))) return 2;
                    auto &c = m->cpu;
                    const auto stop = phase < 2 ? lookup("PRCSLP") : nested ? kGspBack : lookup("SUCIDE");
                    if (!entries[side] || !stop || !gsp_run_until(&c, entries[side], stop)) return 2;
                    if (phase < 2) {
                        if (c.r[A0] != (phase == 0 ? 2u : 4u)) return 1;
                        entries[side] = gsp_pop(&c);
                    }
                }
                const bool typed = events[1].kinds == (phase == 0 ?
                    std::vector<SoundEvent::Kind>{SoundEvent::reset_asserted, SoundEvent::reset_released} : phase == 1 ?
                    std::vector<SoundEvent::Kind>{SoundEvent::boot_pulse} :
                    std::vector<SoundEvent::Kind>{SoundEvent::command_word, SoundEvent::command_word});
                if (!typed || entries[0] != entries[1] || events[0].bytes != events[1].bytes ||
                    !same_port(a.sound, b.sound) || a.pic_running != b.pic_running || a.pic_last_cmd != b.pic_last_cmd ||
                    a.pic_index != b.pic_index || a.pic_bit12 != b.pic_bit12 || !machine_comparison::same(a, b) || a.cmos != b.cmos) {
                    std::fprintf(stderr, "sound reset map %u nested %d volume %u phase %u typed %d ST %08x/%08x\n",
                                 map, nested, volume, phase, typed, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                if (phase == 0 && (b.sound.reply_count != 2 || b.sound.replies[0] != 0x79 || b.sound.replies[1] != 1)) {
                    std::fputs("Sound reset boot report differs\n", stderr);
                    return 1;
                }
                if (phase == 1 && (b.sound.reply_count != 1 || b.sound.replies[0] != 1)) return 1;
            }
            ++cases;
        }
    std::printf("%u sound resets matched both waits, replies and return across all five maps\n", cases);
    return 0;
}

int check_reset_snapshots()
{
    using Tick = screen_bench::Process::Tick;
    unsigned replays = 0;
    for (const auto *wake_name : {"DCSSOUND::__here216.wake1", "DCSSOUND::__here216.wake2"}) {
        std::vector<Tick> reference;
        std::vector<std::vector<int>> audio;
        for (bool save_cpp : {false, true}) {
            screen_bench::Process run;
            if (!run.init(save_cpp, true)) return 2;
            run.parent = run.sym("PRCSTR"); // Cold-start allocation order begins with the quiet reset task.
            const auto target = run.sym(wake_name);
            unsigned waits = 0;
            do {
                if (++waits > 12 || !run.core.step({}) || (save_cpp && run.core.used_virtual_cpu())) return 2;
            } while (run.core.peek32(run.parent + P::PWAKE) != target);
            const char *file = save_cpp ? "quiet_reset_cpp.state" : "quiet_reset_original.state";
            if (!run.core.save_state(file)) return 2;
            for (bool load_cpp : {false, true}) {
                screen_bench::Process replay;
                replay.parent = run.parent;
                if (!replay.init(load_cpp, true) || !replay.core.load_state(file)) return 2;
                std::vector<Tick> ticks;
                const bool record = !save_cpp && !load_cpp;
                for (unsigned frame = 0; frame < 12; ++frame) {
                    if (!replay.step({}, ticks) || (load_cpp && replay.core.used_virtual_cpu())) return 2;
                    auto bytes = replay.core.take_sound_bytes();
                    if (record) audio.push_back(std::move(bytes));
                    else if (ticks.back() != reference[frame] || bytes != audio[frame]) {
                        std::fprintf(stderr, "reset snapshot %s frame %u save C++ %d load C++ %d\n",
                                     wake_name, frame, save_cpp, load_cpp);
                        return 1;
                    }
                }
                if (replay.word(replay.sym("doing_dcs_reset"))) return 1;
                if (record) reference = std::move(ticks);
                ++replays;
            }
            std::remove(file);
        }
    }
    std::printf("%u cold-start sound replays matched across both saved wakes\n", replays);
    return 0;
}

int check_boot_tone()
{
    const auto dir = std::filesystem::path("sound_reset_fixture");
    const auto commands = dir / "sounds.txt", wave = dir / "tone.wav";
    std::error_code error;
    std::filesystem::create_directory(dir, error);
    if (error) return 2;
    const char table[] = "rate 1000\nboot tone.wav\nsound 0001 1 tone.wav 0 0 4\n";
    // Four frames of 16-bit mono PCM at 1000 Hz, with a constant nonzero level.
    const uint8_t pcm[] = {
        'R','I','F','F',44,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,
        0xe8,0x03,0,0,0xd0,0x07,0,0,2,0,16,0,'d','a','t','a',8,0,0,0,
        0x10,0x27,0x10,0x27,0x10,0x27,0x10,0x27
    };
    if (!(std::ofstream(commands) << table) ||
        !std::ofstream(wave, std::ios::binary).write(reinterpret_cast<const char *>(pcm), sizeof pcm)) return 2;
    audio::Player reference, candidate;
    std::string message;
    if (!reference.open(dir.string(), 1000, message) || !candidate.open(dir.string(), 1000, message)) return 2;
    for (auto *player : {&reference, &candidate}) {
        player->set_board_master(true);
        player->set_volume(1);
    }
    auto send = [&](SoundEvent::Kind kind, int value = 0) {
        const SoundEvent event{kind, value};
        event.write_port_bytes([&](int byte) { reference.byte(byte); });
        candidate.event(event);
    };
    auto render = [&](int frames, int16_t expected) {
        std::vector<int16_t> a(2 * frames), b(2 * frames);
        reference.render(a.data(), frames);
        candidate.render(b.data(), frames);
        return a == b && *std::max_element(b.begin(), b.end()) == expected;
    };
    send(SoundEvent::command_word, 1);
    if (!render(4, 10000)) return 1;
    send(SoundEvent::reset_asserted);
    send(SoundEvent::command_word, 1);
    if (!render(8, 0)) return 1;
    send(SoundEvent::reset_released);
    if (!render(2602, 10000)) return 1;
    send(SoundEvent::reset_asserted);
    send(SoundEvent::reset_released);
    send(SoundEvent::boot_pulse, 1);
    if (!render(2700, 0)) {
        std::fputs("The quiet reset played a boot tone\n", stderr);
        return 1;
    }
    send(SoundEvent::command_word, 0x55aa);
    send(SoundEvent::command_word, 0x807f);
    send(SoundEvent::command_word, 1);
    if (!render(4, 5019)) return 1;
    std::filesystem::remove(commands, error);
    std::filesystem::remove(wave, error);
    std::filesystem::remove(dir, error);
    std::puts("Mixer matched held silence, the full boot tone, quiet boot and restored volume");
    return 0;
}
}

int check_reset()
{
    if (const int result = check_reset_routines()) return result;
    if (const int result = check_reset_snapshots()) return result;
    return check_boot_tone();
}

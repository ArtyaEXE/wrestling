#include "../machine_compare.h"
#include "../screen_process.h"
#include "game/game.h"
#include <array>
#include <vector>

namespace wwf::game {
bool register_announcer_queue(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
bool loop_sleep;
int pause(gsp_t *c) { loop_sleep = false; c->pc = kGspBack; return 1; }
int poll(gsp_t *c) { loop_sleep = true; c->pc = kGspBack; return 1; }
void sound_byte(void *ctx, int value) { static_cast<std::vector<int> *>(ctx)->push_back(value); }

int check_saved_sounds()
{
    using namespace eq::mproc;
    struct Route { const char *entry, *wake; uint32_t clip, delay; size_t bytes; };
    const Route routes[] = {
        {"ANNOUNCE_VOICE", "DCSSOUND::DO_TRIPLE_SOUND.wake", 7, 7, 2},
        {"ANNOUNCE_VOICE", "DCSSOUND::NO_RESET_QUEUE2.wake", 0xe1, 18, 2},
        {"ring_bell", "DCSSOUND::ring_bell.wake1", 0, eq::display::TSEC / 3, 4},
    };
    struct Sample {
        screen_bench::Process::Tick tick;
        std::vector<int> bytes;
    };
    for (const auto &route : routes) {
        std::vector<Sample> reference;
        for (bool save_cpp : {false, true}) {
            screen_bench::Process run;
            if (!run.init(save_cpp, true) || !run.restore(route.entry)) return 2;
            run.core.poke32(run.sym("ACTIVE"), run.parent);
            run.core.poke32(run.parent, 0);
            run.word(run.sym("SOUNDSUP"), 0);
            run.word(run.sym("ENDLESS_SOUND"), 0);
            for (auto name : {"chan1pri", "chan2pri", "chan3pri", "chan4pri", "vincedur"}) run.word(run.sym(name), 0);
            if (route.clip) {
                const auto queue = run.sym("ANNOUNCE_QUEUE");
                run.word(queue, route.clip);
                run.word(queue + 16, 0xe0);
                run.core.poke32(run.sym("CURRENT_ANN_QUEUE"), queue);
                run.core.poke32(run.sym("NEXT_ANN_QUEUE"), queue + 32);
            }
            if (!run.core.step({}) || (save_cpp && run.core.used_virtual_cpu())) return 2;
            const auto sound = run.core.take_sound_events();
            const bool whole_command = sound.size() == 1 && sound[0].kind == audio::SoundEvent::command_word;
            if (run.core.peek32(run.parent + PWAKE) != run.sym(route.wake) || run.word(run.parent + PTIME) != route.delay ||
                (save_cpp ? !whole_command : sound.size() != 2)) {
                std::fprintf(stderr, "%s first sleep did not match timer or sound writes, candidate %d\n", route.wake, save_cpp);
                return 1;
            }
            const char *file = save_cpp ? "sound_process_cpp.state" : "sound_process_original.state";
            if (!run.core.save_state(file)) return 2;
            for (bool load_cpp : {false, true}) {
                screen_bench::Process replay;
                replay.parent = run.parent;
                if (!replay.init(load_cpp, true) || !replay.core.load_state(file)) return 2;
                std::vector<screen_bench::Process::Tick> ticks;
                size_t bytes = 0;
                const bool record = !save_cpp && !load_cpp;
                for (unsigned frame = 0; frame < 44; ++frame) {
                    if (!replay.step({}, ticks) || (load_cpp && replay.core.used_virtual_cpu())) return 2;
                    auto traffic = replay.core.take_sound_bytes();
                    bytes += traffic.size();
                    if (record) reference.push_back({ticks.back(), std::move(traffic)});
                    else if (ticks.back() != reference[frame].tick || traffic != reference[frame].bytes) {
                        std::fprintf(stderr, "%s diverged after restore on frame %u, save C++ %d load C++ %d\n",
                                     route.wake, frame + 1, save_cpp, load_cpp);
                        return 1;
                    }
                }
                if (bytes != route.bytes) return 1;
            }
            std::remove(file);
        }
    }
    std::puts("Bell and both queue waits matched for 44 frames in all four save/load combinations");
    return 0;
}

int check_saved_sound_queue()
{
    using namespace eq::mproc;
    using audio::SoundEvent;
    enum Setup { whole, pending_high, released_reset };
    for (auto setup : {whole, pending_high, released_reset}) {
        std::vector<int> reference;
        uint64_t hash = 0;
        for (bool save_cpp : {false, true}) {
            screen_bench::Process run;
            if (!run.init(save_cpp, true) || !run.restore("ring_bell")) return 2;
            run.core.poke32(run.sym("ACTIVE"), run.parent);
            run.core.poke32(run.parent, 0);
            run.word(run.sym("SOUNDSUP"), 0);
            for (auto name : {"chan1pri", "chan2pri", "chan3pri", "chan4pri"}) run.word(run.sym(name), 0);
            run.core.take_sound_events();
            if (setup == whole && !run.core.step({})) return 2;
            if (setup != whole) {
                const auto port = run.core.peek32(run.sym("_coin_counter_addr"));
                run.core.poke32(port, 0x30);
                run.core.poke32(port, 0x20);
            }
            if (setup == pending_high) {
                run.core.poke32(eq::sys::SOUND, 0); // Bypass the self-test first.
                run.core.take_sound_events();
                run.core.poke32(eq::sys::SOUND, 0x12);
            }
            const char *file = save_cpp ? "sound_queue_cpp.state" : "sound_queue_original.state";
            if (!run.core.save_state(file)) return 2;
            for (bool load_cpp : {false, true}) {
                screen_bench::Process replay;
                if (!replay.init(load_cpp, true) || !replay.core.load_state(file)) return 2;
                const auto queued = replay.core.take_sound_events();
                const auto stored = setup == pending_high ? 1u : 2u;
                if (queued.size() != stored || !std::all_of(queued.begin(), queued.end(), [](SoundEvent event) {
                        return event.kind == SoundEvent::port_byte;
                    })) return 1;
                std::vector<int> bytes;
                for (auto event : queued) bytes.push_back(event.value);
                if (!replay.core.step({})) return 2;
                const auto next = replay.core.take_sound_events();
                const bool direct = setup == pending_high && load_cpp;
                if (next.size() != (setup == whole ? 0u : direct ? 1u : 2u) ||
                    !std::all_of(next.begin(), next.end(), [&](SoundEvent event) {
                        return event.kind == (direct ? SoundEvent::command_word : SoundEvent::port_byte);
                    })) return 1;
                for (auto event : next) event.write_port_bytes([&](int value) { bytes.push_back(value); });
                if (!save_cpp && !load_cpp) {
                    reference = bytes;
                    hash = replay.core.game_hash();
                } else if (bytes != reference || hash != replay.core.game_hash()) {
                    std::fprintf(stderr, "sound queue snapshot setup %u save C++ %d load C++ %d\n",
                                 unsigned(setup), save_cpp, load_cpp);
                    return 1;
                }
            }
            std::remove(file);
        }
    }
    std::puts("Queued commands, half commands and reset markers matched in all 12 sound queue reloads");
    return 0;
}
}

int check_queue()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!b.bind_gameplay_audio(error)) return 2;
    const auto first = a.symbol("ANNOUNCE_QUEUE"), end = a.symbol("EOF_ANNOUNCE_QUEUE");
    const auto process = a.symbol("ANNOUNCE_VOICE"), voice = a.symbol("DCSSOUND::NO_RESET_QUEUE2.wake");
    const auto effect = a.symbol("DCSSOUND::DO_TRIPLE_SOUND.wake");
    for (unsigned channel = 0; channel <= 4; ++channel) for (unsigned variant = 0; variant < 4; ++variant) {
        std::vector<int> bytes[2];
        const auto begin = variant & 1 ? end - 16 : first;
        const std::array<uint32_t, 6> calls = {0xffff, 0xdf, 0xe0, 7, 0xe2, 0x8000};
        for (auto *m : {&a, &b}) {
            gsp_native_clear();
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes = m->ram.data();
            auto sym = [&](const char *name){return m->symbol(name);};
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            m->user = &bytes[m == &b];
            m->sound_byte = sound_byte;
            auto pos = begin;
            for (auto sound : calls) {
                wr_word(&c, pos, sound);
                pos = pos + 16 == end ? first : pos + 16;
            }
            wr_long(&c, sym("CURRENT_ANN_QUEUE"), begin);
            wr_long(&c, sym("NEXT_ANN_QUEUE"), pos);
            wr_word(&c, sym("SOUNDSUP"), variant & 2);
            wr_word(&c, sym("ENDLESS_SOUND"), channel);
        }
        auto entry = process;
        for (unsigned i = 0; i <= calls.size(); ++i) {
            uint32_t next[2]{};
            for (auto *m : {&a, &b}) {
                auto sym = [&](const char *name){return m->symbol(name);};
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                if ((m == &b && !register_announcer_queue(sym, error)) ||
                    !gsp_native_register(sym("PRCSLP"), 1, pause, "sleep") ||
                    !gsp_native_register(sym("PRCLSP"), 1, poll, "poll")) return 2;
                auto &c = m->cpu;
                if (i == 1 || i == 2) wr_word(&c, sym("ENDLESS_SOUND"), channel);
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
                next[m == &b] = loop_sleep ? c.r[A7] : gsp_pop(&c);
            }
            if (next[0] != next[1] || bytes[0] != bytes[1] || !machine_comparison::same(a, b)) {
                std::fprintf(stderr, "announcer channel %u variant %u step %u, wake %08x/%08x, flags %08x/%08x\n",
                             channel, variant, i, next[0], next[1], gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            const auto expected = i == calls.size() || calls[i] >= 0x8000 ? process : (calls[i] < 0xe0 ? effect : voice);
            if (next[0] != expected) return 2;
            entry = next[0];
        }
    }
    if (const int result = check_saved_sounds()) return result;
    return check_saved_sound_queue();
}

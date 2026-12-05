#include "../match_sound_tables.h"
#include <cstdio>
#include <set>
#include <string_view>

namespace {
using namespace wwf;
using namespace game;

struct Result {
    sound_bench::Output sound;
    uint32_t random = 0, command = 0;
};

int run(const char *name, unsigned repeat, uint32_t seed, bool muted, bool cpp, Result &out)
{
    machine::Machine machine;
    std::string error;
    if (!machine.init("../../xlat", error)) return 2;
    if (cpp && !sound_bench::erase_match_sound_tables(machine)) return 2;
    auto sym = [&](const char *name) { return machine.symbol(name); };
    if (repeat == 4 && std::string_view(name) == "DO_DOINK_SLAM") {
        const auto boundary = sym("DOINK_WHICH_SLAM") + 3 * 16;
        if (boundary != sym("DO_CHOKE")) return 2;
        if (cpp) {
            if (!sound_bench::erase_sound_table(machine, boundary, boundary + 16)) return 2;
        } else if (gsp_rd(&machine.cpu, boundary, 16) != sound_data::kFourthDoinkSlamWord) return 2;
    }
    gsp_native_clear();
    if (cpp && !native::register_all(sym, error)) return 2;
    const auto callback = sym(name), start = sym("_next_command1");
    if (!callback || !start) return 2;
    auto &c = machine.cpu;
    unsigned visits = 0;
    gsp_block_profile profile{nullptr, callback, &visits,
        [](void *n, uint32_t) { ++*static_cast<unsigned *>(n); }, nullptr};
    c.block_profile = &profile;
    sound_bench::prepare(machine);
    out.sound.attach(machine);
    wr_long(&c, sym("RAND"), seed);
    wr_word(&c, sym("SOUNDSUP"), muted);
    gsp_set_st(&c, 0x30);
    c.r[SP] = eq::sys::STCKST;
    c.r[A13] = sym("SPRCSTR");
    c.r[A10] = c.r[A13] + eq::plyr::ANIMODE;
    wr_word(&c, c.r[A13] + eq::plyr::RPT_COUNT, repeat);
    // Run the real ANI_CODE and ANI_END opcodes around the selected callback.
    const auto script = sym("ram_lst");
    c.r[A4] = script;
    wr_word(&c, script, 0x801e);
    wr_long(&c, script + 16, callback);
    wr_word(&c, script + 48, 0x8049);
    if (!call(&c, start)) return 1;
    const auto *handler = gsp_native_find(start);
    const auto *voice = gsp_native_find(callback);
    if (cpp && (!handler || !handler->calls || !voice || voice->calls || visits)) return 1;
    if (!cpp && visits != 1) return 1;
    out.random = rd_long(&c, sym("RAND"));
    out.command = rd_word(&c, sym("chan1snd"));
    return 0;
}

bool compare(const char *name, unsigned repeat, uint32_t seed, bool muted, Result &reference)
{
    Result candidate;
    return !run(name, repeat, seed, muted, false, reference)
        && !run(name, repeat, seed, muted, true, candidate)
        && reference.sound.writes == candidate.sound.writes
        && reference.random == candidate.random && reference.command == candidate.command;
}
}

int check_callback_sounds()
{
    for (unsigned repeat = 0; repeat < 6; ++repeat) {
        Result out;
        if (!compare("DO_DOINK_SLAM", repeat, 0, false, out)) {
            std::fprintf(stderr, "slam differs at repeat %u\n", repeat);
            return 1;
        }
        if ((repeat == 0 && out.sound.writes.empty()) || (repeat == 5 && !out.sound.writes.empty())) return 1;
    }
    for (const char *name : {"GOUGE_SOUND", "DO_RAZOR_RUG_SPEECH", "CALL_BONE_BREAK"}) {
        for (unsigned repeat : {0u, 1u, 4u, 5u}) {
            for (bool muted : {false, true}) {
                Result out;
                if (!compare(name, repeat, 0x55555555u, muted, out)) {
                    std::fprintf(stderr, "%s differs at repeat %u, muted %d\n", name, repeat, muted);
                    return 1;
                }
            }
        }
    }
    std::set<uint32_t> commands;
    for (auto seed : {0u, 0x55555555u, 0x55555554u, 0xffffffffu}) {
        for (bool muted : {false, true}) {
            Result out;
            if (!compare("DO_FLAME_SND", 0, seed, muted, out) || out.sound.writes.empty() != muted) {
                std::fprintf(stderr, "flame sound differs at seed %08x, muted %d\n", seed, muted);
                return 1;
            }
            if (!muted) {
                commands.insert(out.command);
                std::printf("seed %08x RAND %08x command %u\n", seed, out.random, out.command);
            }
        }
    }
    if (commands != std::set<uint32_t>{1228, 1232}) {
        std::fprintf(stderr, "flame seeds produced %zu distinct sound commands\n", commands.size());
        return 1;
    }
    std::puts("Doink slam and both Bam Bam flame sounds matched at the animation opcode");
    return 0;
}

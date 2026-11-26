#include "core.h"
#include "game/game.h"
#include "machine/machine.h"
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
using namespace wwf;
using namespace wwf::game;

bool replay(bool cpp, const std::string &path, int frames, std::vector<uint64_t> &hashes, bool capture)
{
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.free_play = cfg.skip_selftest = false;
    cfg.natives = cpp;
    Core game;
    machine::Machine inspect;
    std::string error;
    if (!inspect.init(cfg.prog_dir, error) || !game.init(cfg, error) || !game.load_state(path))
        return false;
    auto sym = [&](const char *name) { return game.symbol(name); };
    const std::array<uint32_t, 2> waits{sym("UTIL::WIPEOUT.after_dirq_wait"), sym("UTIL::WIPEOUT2.after_dirq_wait")};
    unsigned seen = 0;
    for (int i = 0; i < frames; ++i) {
        // Inputs held and pulsed by fight_2p during this interval.
        const auto f = game.frame_count();
        ArcadeInput in{};
        in.player[0] = BTN_RIGHT;
        in.player[1] = BTN_LEFT;
        if ((f - 3000) % 8 < 4)
            in.player[0] |= BTN_PUNCH;
        if ((f - 3004) % 12 < 6)
            in.player[1] |= BTN_KICK;
        if ((f - 3500) % 20 < 10)
            in.player[0] |= BTN_SUPER_PUNCH;
        if ((f - 3600) % 24 < 12)
            in.player[1] |= BTN_SUPER_KICK;
        if ((f - 5000) % 40 < 20)
            in.player[1] |= BTN_BLOCK;
        if (!game.step(in))
            return false;
        hashes.push_back(game.game_hash());
        if (!capture || seen == 3)
            continue;
        const std::string file = cpp ? "selection_cpp.state" : "selection_original.state";
        if (!game.save_state(file) || !inspect.load_state(file))
            return false;
        auto &cpu = inspect.cpu;
        if (cpu.pc != sym("dirqwlp"))
            continue;
        const auto parent = rd_long(&cpu, cpu.r[SP] + 32);
        if (parent != sym("SELECT::pin_speed_in_case.after_wipeout") &&
            parent != sym("SELECT::select_screen.after_wipeout"))
            continue;
        for (unsigned phase = 0; phase < waits.size(); ++phase) {
            if (rd_long(&cpu, cpu.r[SP]) != waits[phase])
                continue;
            if (!game.save_state(file + std::to_string(phase)))
                return false;
            seen |= 1u << phase;
        }
    }
    if (capture && seen != 3)
        std::fprintf(stderr, "selection IRQ phases observed: %u/3\n", seen);
    return !capture || seen == 3;
}
} // namespace

int check_screen_wipe()
{
    std::vector<uint64_t> original, actual;
    if (!replay(false, "selection.state", 12, original, true) || !replay(true, "selection.state", 12, actual, true) ||
        actual != original)
        return 1;
    for (unsigned phase : {0u, 1u}) {
        std::vector<uint64_t> reference;
        for (bool source : {false, true}) {
            const auto path =
                std::string(source ? "selection_cpp.state" : "selection_original.state") + std::to_string(phase);
            for (bool cpp : {false, true}) {
                std::vector<uint64_t> frames;
                if (!replay(cpp, path, 12, frames, false))
                    return 1;
                if (reference.empty())
                    reference = frames;
                if (frames != reference)
                    return 1;
            }
        }
    }
    std::puts("Both display interrupts matched for all four original/C++ save and restore combinations");
    return 0;
}

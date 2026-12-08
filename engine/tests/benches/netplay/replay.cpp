// Correct a six-frame input prediction repeatedly on the same live Core.
#include "core.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

int main(int argc, char **argv)
{
    using namespace wwf;
    using Clock = std::chrono::steady_clock;
    if (argc != 3) return 2;
    CoreConfig cfg;
    cfg.prog_dir = "../xlat";
    cfg.gen_dir = cfg.art_dir = "../xlat/gen";
    cfg.img_dir = argv[1];
    cfg.unlimited_select = cfg.training_mode = cfg.hide_select_free_play = true;
    Core core;
    std::string error;
    if (!core.init(cfg, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const auto expected = std::stoull(argv[2], nullptr, 16);
    auto steps = [&](uint16_t buttons) {
        ArcadeInput input;
        input.player[1] = buttons;
        for (int i = 0; i < 6; ++i) {
            if (!core.step(input)) return false;
            core.take_sound_bytes();
        }
        return true;
    };
    std::array<double, 100> restore_and_replay_ms{};
    for (double &elapsed : restore_and_replay_ms) {
        if (!core.load_state("start.state") || !steps(0) || core.state_hash() == expected) return 1;
        const auto before = Clock::now();
        if (!core.load_state("start.state") || !steps(BTN_LEFT | BTN_PUNCH)) return 1;
        elapsed = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
        if (core.state_hash() != expected) {
            std::fprintf(stderr, "Corrected state differs from the uninterrupted fight\n");
            return 1;
        }
    }
    std::sort(restore_and_replay_ms.begin(), restore_and_replay_ms.end());
    std::printf("100 hot rollbacks, file restore + six steps in ms: median %.3f, p95 %.3f, max %.3f\n",
                restore_and_replay_ms[49], restore_and_replay_ms[94], restore_and_replay_ms.back());
    return 0;
}

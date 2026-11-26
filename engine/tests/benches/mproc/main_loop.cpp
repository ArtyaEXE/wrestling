#include "core.h"
#include "game/game.h"
#include "machine/machine.h"
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;

ArcadeInput input(unsigned frame)
{
    ArcadeInput in{};
    in.player[0] = (frame & 1) ? BTN_PUNCH : BTN_RIGHT;
    in.player[1] = (frame & 2) ? BTN_KICK : BTN_LEFT;
    return in;
}

CoreConfig config(bool cpp)
{
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.free_play = cfg.skip_selftest = false;
    cfg.natives = cpp;
    return cfg;
}
}

int check_main_loop()
{
    using namespace wwf;
    using namespace game;
    std::vector<std::array<uint64_t, 5>> expected;
    unsigned expected_frame = 0;
    for (bool save_cpp : {false, true}) {
        const char *snapshot = save_cpp ? "mproc_main_cpp.state" : "mproc_main_original.state";
        std::string error;
        unsigned frame = 0;
        {
            Core game;
            machine::Machine inspect;
            // Machine initialization selects the CPU's RAM; initialize the running core last.
            if (!inspect.init("../../xlat", error) || !game.init(config(save_cpp), error) || !game.load_state("ladder.state")) {
                std::fprintf(stderr, "main capture init: %s\n", error.c_str());
                return 2;
            }
            for (; frame < 24; ++frame) {
                if (!game.step(input(frame)) || !game.save_state(snapshot) || !inspect.load_state(snapshot)) {
                    std::fprintf(stderr, "main capture at %u: %s\n", frame, game.error().c_str());
                    return 2;
                }
                if (inspect.cpu.pc == game.symbol("__blk2#lp2") &&
                    game.peek32(inspect.cpu.r[SP]) == game.symbol("WRESTLE::mainlp.after_process_dispatch")) break;
            }
            if (frame == 24 || (save_cpp && frame != expected_frame)) return 1;
            expected_frame = frame;
        }
        for (bool load_cpp : {false, true}) {
            Core game;
            if (!game.init(config(load_cpp), error) || !game.load_state(snapshot)) {
                std::fprintf(stderr, "main replay init native=%d: %s\n", load_cpp, error.c_str());
                return 2;
            }
            const auto count = game.symbol("PCNT"), random = game.symbol("RAND");
            const auto active = game.symbol("ACTIVE"), switches = game.symbol("swstack_p");
            auto last = game.peek32(count);
            std::vector<std::array<uint64_t, 5>> actual;
            for (unsigned tick = 1; tick <= 12; ++tick) {
                if (!game.step(input(frame + tick))) {
                    std::fprintf(stderr, "main replay tick=%u native=%d: %s\n", tick, load_cpp, game.error().c_str());
                    return 2;
                }
                const auto now = game.peek32(count);
                if (now != last + 1) return 1;
                last = now;
                actual.push_back({now, game.peek32(random), game.peek32(active), game.peek32(switches), game.game_hash()});
            }
            if (expected.empty()) expected = actual;
            else if (actual != expected) return 1;
        }
        std::remove(snapshot);
    }
    std::puts("Main loop returned through the saved dispatch frame in all four combinations; twelve ticks matched");
    return 0;
}

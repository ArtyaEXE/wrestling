#include "game/palette.h"
#include "../screen_process.h"

int check_cycle_process()
{
    using namespace screen_bench;
    for (bool table : {false, true}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false, true}) {
            Process run;
            if (!run.init(cpp) || !run.restore(table ? "CYCLE_TABLE" : "COLCYC")) return 2;
            const auto palettes = run.sym("PALRAM"), palette = run.core.peek32(palettes);
            if (!palette || !run.sym("cycram") || !run.sym("COLTAB2")) return 2;
            const auto p = run.parent;
            run.core.poke32(p + P::PA8, table ? (10u << 16) | 7u : palette);
            run.core.poke32(p + P::PA9, table ? palette : run.sym("cycram"));
            run.core.poke32(p + P::PA10, table ? run.sym("COLTAB2") : (2u << 16) | 5u);
            run.core.poke32(p + P::PA11, 3);
            const auto wake = run.sym(table ? "UTIL::__blk45.loop.wake" : "UTIL::CCYCBSLP.wake");
            std::vector<Process::Tick> frames;
            unsigned rotations = 0;
            for (unsigned frame = 0; frame < 50; ++frame) {
                if (frame == 33 && table) run.core.poke32(palettes, palette + 16);
                if (!run.step({}, frames)) return 1;
                if (cpp && frames.back() != expected[frame]) {
                    std::fprintf(stderr, "scheduled palette table %d diverged on frame %u\n", table, frame);
                    return 1;
                }
                if (frames.back()[1] == wake && frames.back()[2] == 3) ++rotations;
            }
            if (rotations < 8) return cpp ? 1 : 2;
            if (!cpp) expected = std::move(frames);
            else if (!gsp_native_find(wake) || !gsp_native_find(wake)->calls) return 1;
        }
    }
    std::puts("Both color cycles matched 50 frames of scheduler, vblank and visible game state");
    return 0;
}

#include "core.h"
#include "cpu/gsp.h"
#include "xlat/eq.h"
#include <cstdio>

int check_startup_tasks()
{
    using namespace wwf;
    namespace P = eq::mproc;
    namespace G = eq::game;
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.fixed_frame = true;
    for (bool native : {false, true}) {
        Core core;
        std::string error;
        cfg.natives = native;
        if (!core.init(cfg, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
        // Finish cold start but keep the scheduler from running the newly created tasks.
        core.set_frame_insns(1);
        if (!core.step({})) { std::fprintf(stderr, "%s\n", core.error().c_str()); return 2; }
        const auto queue = core.symbol("ANNOUNCE_QUEUE");
        if (!queue || core.peek32(core.symbol("NEXT_ANN_QUEUE")) != queue ||
            core.peek32(core.symbol("CURRENT_ANN_QUEUE")) != queue) {
            std::fprintf(stderr, "announcer queue is not at its initial position\n");
            return 1;
        }
        const auto first = core.symbol("PRCSTR");
        auto slot = core.peek32(core.symbol("ACTIVE"));
        // GETPRC inserts at the head. Allocation order is sound reset, voice, attract.
        const struct { unsigned index, pid; const char *entry; } tasks[] = {
            {2, G::AMODE_PID, "attract_mode"}, {1, G::VOICE_PID, "ANNOUNCE_VOICE"},
            {0, G::QSNDRST_PID, "qsndrst_proc"}
        };
        for (const auto &task : tasks) {
            const auto pc = core.symbol(task.entry);
            if (!pc || slot != first + task.index * P::PRCSIZ ||
                (core.peek32(slot + P::PROCID) & 0xffff) != task.pid ||
                core.peek32(slot + P::PWAKE) != pc ||
                (core.peek32(slot + P::PTIME) & 0xffff) != 1 ||
                core.peek32(slot + P::PSPTR) != slot + P::PRCSIZ) {
                std::fprintf(stderr, "%s startup task %s: unexpected slot or context at %08x\n",
                             native ? "native" : "original", task.entry, slot);
                return 1;
            }
            slot = core.peek32(slot + P::PLINK);
        }
        if (slot || core.peek32(core.symbol("FREE")) != first + 3 * P::PRCSIZ) {
            std::fprintf(stderr, "unexpected end of startup task lists\n");
            return 1;
        }
        const auto *entry = gsp_native_find(core.symbol("GETPRC"));
        if (native && entry && entry->calls) {
            std::fprintf(stderr, "startup dispatched GETPRC\n");
            return 1;
        }
    }
    std::puts("three startup tasks matched in slot, order, ID, wake PC, delay and stack");
    return 0;
}

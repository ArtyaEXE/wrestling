// Start an original scheduler process at a named entry and observe its real sleeps and children.
#pragma once
#include "core.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>
#include <vector>

namespace screen_bench
{
using namespace wwf;
namespace P = eq::mproc;
struct Process {
    Core core;
    uint32_t parent = 0, other = 0;
    uint32_t sym(const char *name) const { return core.symbol(name); }
    uint32_t word(uint32_t address) { return core.peek32(address) & 0xffffu; }
    void word(uint32_t address, uint32_t value)
    {
        core.poke32(address, (core.peek32(address) & 0xffff0000u) | (value & 0xffffu));
    }
    bool init(bool cpp, bool free_play = false)
    {
        CoreConfig cfg;
        cfg.gen_dir = "../../xlat/gen";
        cfg.prog_dir = "../../xlat";
        cfg.img_dir = WWF_BENCH_IMAGES;
        cfg.skip_selftest = cfg.free_play = free_play;
        cfg.natives = cpp;
        std::string error;
        return core.init(cfg, error);
    }
    bool restore(const char *entry)
    {
        parent = other = 0;
        if (!core.load_state("ladder.state"))
            return false;
        const auto original = sym("PROGRESS::STILL_PROGRESS.wake");
        for (auto p = core.peek32(sym("ACTIVE")); p; p = core.peek32(p)) {
            if (core.peek32(p + P::PWAKE) == original)
                parent = p;
            else if (!other)
                other = p;
        }
        if (!parent || !other || !sym(entry))
            return false;
        core.poke32(parent + P::PWAKE, sym(entry));
        word(parent + P::PTIME, 1);
        // RETP has a valid scheduler destination if the process returns to its caller.
        const auto stack = parent + P::PRCSIZ - 32;
        core.poke32(parent + P::PSPTR, stack);
        core.poke32(stack, sym("SUCIDE"));
        return true;
    }
    using Tick = std::array<uint64_t, 8>;
    bool step(ArcadeInput input, std::vector<Tick> &trace)
    {
        if (!core.step(input))
            return false;
        trace.push_back({core.game_hash(), core.peek32(parent + P::PWAKE), word(parent + P::PTIME),
                         core.peek32(parent + P::PA8), core.peek32(parent + P::PA9), core.peek32(parent + P::PA10),
                         core.peek32(parent + P::PA11), core.peek32(parent + P::PSPTR)});
        return true;
    }
};
} // namespace screen_bench

#include "game/select_navigation.h"
#include "machine/machine.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game
{
bool register_images(const SymbolLookup &, std::string &);
}

int check_select_navigation()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error))
        return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto wait = sym("__blk260#waitloop"), adjust = sym("__blk260#adjust"), confirm = sym("__blk260#but_hit");
    const auto rand = sym("RAND"), step = sym("SELECT::__blk260.waitloop.wake") + 0x1d0;
    const auto progress = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                       [&](const auto &mod) { return mod.start <= step && step < mod.end; });
    if (!step || progress == gsp_modules + gsp_nmodules || !register_images(sym, error))
        return 2;
    gsp_native_clear(); // initialize RNDRNG0's data lookup, then run the original as the reference
    const uint32_t entries[] = {step, sym("__blk260#stick_down"), sym("__blk260#stick_up"), sym("__blk260#stick_left"),
                                sym("__blk260#stick_right")};
    const uint32_t directions[] = {0, 2, 1, 4, 8};
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 5; ++mode)
        for (unsigned slot = 0; slot < 8; ++slot)
            for (unsigned target = 0; target < 8; ++target)
                for (unsigned seed = 1; seed <= (mode ? 1u : 24u); ++seed)
                    for (unsigned turns : {1u, 14u}) {
                        c = blank;
                        c.r[SP] = 0x01278000;
                        c.r[A13] = 0x01230000;
                        c.r[A11] = slot;
                        c.r[A7] = turns;
                        wr_word(&c, c.r[A13] + kSelectDestination, target);
                        const auto rng = seed * 0x5bac8713u;
                        const auto hcount = rng ^ 0xc26a39b4u;
                        wr_long(&c, rand, rng);
                        m.hcount_seed = hcount;
                        auto initial = c;
                        c.pc = entries[mode];
                        for (int i = 0; i < 100; ++i) {
                            if (c.pc == wait || c.pc == adjust || c.pc == confirm)
                                break;
                            if (c.pc == sym("RNDRNG0")) {
                                const auto parent = rd_long(&c, c.r[SP]);
                                if (!gsp_run_until(&c, c.pc, parent))
                                    return 2;
                            } else {
                                if (c.pc < progress->start || c.pc >= progress->end)
                                    return 2;
                                c.budget = 1;
                                progress->fn(&c);
                            }
                        }
                        if (c.pc != wait && c.pc != adjust && c.pc != confirm)
                            return 2;
                        const auto want = c.pc == wait     ? CursorAction::wait
                                          : c.pc == adjust ? CursorAction::move
                                                           : CursorAction::confirm;
                        const auto original = c;
                        const auto original_rng = rd_long(&c, rand), original_hcount = m.hcount_seed;
                        c = initial;
                        wr_long(&c, rand, rng);
                        m.hcount_seed = hcount;
                        auto selected = slot;
                        RandomCursorTiming timing{turns, c.r[A6]};
                        const auto action = mode ? move_grid_cursor(selected, directions[mode]) :
                                                   step_random_cursor(&c, selected, timing, target);
                        if (want != action || original.r[A11] != selected || original.r[A7] != timing.moves ||
                            original.r[A6] != timing.delay || original.r[SP] != c.r[SP] ||
                            c.r[A11] != slot || c.r[A7] != turns || c.r[A6] != initial.r[A6] ||
                            original_rng != rd_long(&c, rand) || original_hcount != m.hcount_seed) {
                            std::fprintf(stderr, "grid mismatch mode=%u slot=%u target=%u turns=%u seed=%u\n", mode,
                                         slot, target, turns, seed);
                            return 1;
                        }
                        ++cases;
                    }
    std::printf("%u grid decisions match, including every RNG draw and stack depth\n", cases);
    return 0;
}

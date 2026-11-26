#include "machine/machine.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_ladder_scroll(const native::SymbolLookup &, std::string &);
}
int check_temp_wrestler()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto runner = sym("RUNNING_MAN"), defeated = sym("DEAD_BODIES");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= runner && runner < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    for (unsigned high : {0u, 0x12345600u, 0xfffffe00u})
        for (unsigned low = 0; low < 256; low++) {
            c = blank;
            c.r[15] = 0x01278000;
            gsp_set_st(&c, 0xf0000030u);
            gsp_wr(&c, c.r[15], 32, kGspBack);
            c.pc = sym("SORT_OUT_WRESTLER_NUM");
            c.r[4] = high | low;
            c.budget = 10000;
            auto init = c;
            gsp_native_clear();
            mod->fn(&c);
            auto expect = c;
            c = init;
            if (!game::register_ladder_scroll(sym, error)) return 2;
            mod->fn(&c);
            if (!gsp_native_find(init.pc)->calls || c.pc != expect.pc || std::memcmp(c.r, expect.r, sizeof c.r) ||
                gsp_get_st(&c) != gsp_get_st(&expect)) {
                printf("mismatch addr=%x roster=%x\n", init.pc, init.r[4]);
                return 1;
            }
        }
    puts("768 roster-index tests match");
    return 0;
}

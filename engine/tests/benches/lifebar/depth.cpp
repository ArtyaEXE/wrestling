#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
bool register_lifebar_depth(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
int stop(gsp_t *c) { c->pc = kGspBack; return 1; }
}

int check_depth()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto start = a.symbol("SHIFT_BARS_IN_Z"), wake = a.symbol("SHIFT_BARS_IN_Z_MOTION");
    for (uint32_t threshold : {0u, 0xffff0000u, 0x7fffffffu, 0x80000000u}) for (bool empty : {false, true}) {
        for (auto *m : {&a, &b}) {
            gsp_native_clear();
            if (!m->load_state("ladder.state")) return 2;
            gsp_ram = m->ram.data();
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            wr_long(&c, m->symbol("ZFLIP_POS_VAR"), threshold);
            wr_word(&c, m->symbol("LAST_FLIP"), 1);
            const auto head = m->symbol("OBJLST");
            const auto slots = m->symbol("SPRCSTR");
            const std::array<uint32_t, 10> z = {199u, 200u, 202u, 203u, 204u, 0x1800u + 199, 0x1800u + 200,
                                               0x1800u + 203, 0x1800u + 204, 0xffffu};
            wr_long(&c, head, empty ? 0 : slots);
            for (unsigned i = 0; i < z.size(); ++i) {
                const auto slot = slots + i * eq::mproc::PRCSIZ;
                wr_long(&c, slot, i + 1 < z.size() ? slot + eq::mproc::PRCSIZ : 0);
                wr_long(&c, slot + eq::display::OZVAL, (z[i] << 16) | (12345 + i));
            }
        }
        auto entry = start;
        for (const auto y : {threshold - 1, threshold, threshold, threshold + 1, threshold - 1, threshold - 1, threshold}) {
            for (auto *m : {&a, &b}) {
                gsp_native_clear();
                gsp_ram = m->ram.data();
                auto sym = [&](const char *name){ return m->symbol(name); };
                if ((m == &b && !register_lifebar_depth(sym, error)) || !gsp_native_register(sym("PRCLSP"), 1, stop, "pause")) return 2;
                auto &c = m->cpu;
                wr_long(&c, sym("WORLDTLY"), y);
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "life bar threshold %08x camera %08x empty %d flags %08x/%08x\n",
                             threshold, y, empty, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (a.cpu.r[A7] != wake) return 2;
            entry = wake;
        }
    }
    return 0;
}

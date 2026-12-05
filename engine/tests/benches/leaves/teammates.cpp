#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;

enum class Slot { empty, self, opponent, dead, living };
void roster(machine::Machine &m, unsigned position, Slot selected, unsigned width, bool mixed, unsigned side)
{
    auto &c = m.cpu;
    const auto table = m.symbol("process_ptrs");
    const auto self = m.symbol("PRCSTR");
    wr_word(&c, self + P::PLYR_SIDE, side);
    c.r[A0] = self;
    for (unsigned i = 0; i <= eq::game::NUM_WRES; ++i) {
        const auto kind = i == position ? selected : mixed && i < position ? Slot(1 + i % 3) : Slot::empty;
        const auto member = self + (i + 1) * eq::mproc::SPRCSIZ;
        const auto address = kind == Slot::empty ? 0u : kind == Slot::self ? self : member;
        gsp_wr(&c, table + i * width, width, address);
        wr_word(&c, member + P::PLYR_SIDE, kind == Slot::opponent ? side ^ 1 : side);
        wr_word(&c, member + P::PLYRMODE, kind == Slot::dead ? P::MODE_DEAD : P::MODE_DEAD + 1);
    }
}
}

int check_teammates()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned count = 0;
    for (const char *name : {"ck_any_teammates", "ck_live_teammates"})
        for (unsigned pos = 0; pos <= eq::game::NUM_WRES; ++pos)
            for (auto kind : {Slot::empty, Slot::self, Slot::opponent, Slot::dead, Slot::living})
                for (unsigned width : {31u, 32u})
                    for (unsigned setup = 0; setup < 4; ++setup) {
                        for (auto *m : {&a, &b}) {
                            gsp_native_clear();
                            game_ram_bytes = m->ram.data();
                            auto &c = m->cpu;
                            auto sym = [&](const char *n) { return m->symbol(n); };
                            gsp_set_st(&c, setup & 1 ? 0xf0000030 : 0x30);
                            c.fs[1] = width;
                            for (unsigned r = 0; r < 32; ++r) c.r[r] = 0x1234abcd + r;
                            c.r[SP] = eq::sys::STCKST;
                            roster(*m, pos, kind, width, setup & 2, setup & 1 ? 0xffffu : 0u);
                            if (m == &b && !register_wrestle_leaves(sym, error)) return 2;
                            const auto entry = sym(name);
                            if (!call(&c, entry)) return m == &a ? 2 : 1;
                            if (m == &b && !gsp_native_find(entry)->calls) return 2;
                        }
                        if (!machine_comparison::same(a, b)) {
                            std::fprintf(stderr, "%s slot %u kind %u width %u setup %u flags %08x/%08x\n",
                                         name, pos, unsigned(kind), width, setup, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                            return 1;
                        }
                        ++count;
                    }
    std::printf("%u wrestler team searches matched\n", count);
    return 0;
}

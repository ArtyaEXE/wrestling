#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
bool register_award_options(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
uint32_t next;
int pause(gsp_t *c)
{
    next = gsp_pop(c);
    c->pc = kGspBack;
    return 1;
}
}

int check_powerup_bars()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (unsigned side : {0u, 1u, 2u}) for (bool empty : {false, true}) for (bool carry : {false, true}) {
        for (auto *m : {&a, &b}) {
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes = m->ram.data();
            auto &c = m->cpu;
            c.c = carry;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A8] = side;
            c.r[A9] = 0x87654321;
            c.r[A10] = 999;
            c.r[A11] = 321;
            c.r[A12] = c.r[SP] - 0x3000;
            wr_long(&c, c.r[A12], kGspBack);
            const auto first = m->symbol("SPRCSTR"), stride = eq::mproc::SPRCSIZ;
            wr_long(&c, m->symbol("OBJLST"), empty ? 0 : first);
            const std::array<unsigned, 6> ids{0xe0f, 0xe10, 0xe11, 0xe10, 0xe12, 0xe11};
            for (unsigned i = 0; i < ids.size(); ++i) {
                const auto slot = first + i * stride;
                wr_long(&c, slot, i+1 < ids.size() ? slot + stride : 0);
                wr_word(&c, slot + eq::display::OID, ids[i]);
                wr_word(&c, slot + eq::display::OXPOS, (i%2 == 0 ? 0x8000 : 0x7fff) + i);
            }
        }
        auto entry = a.symbol("move_pu_bars_on");
        for (unsigned tick = 0; tick <= 5; ++tick) {
            uint32_t expected = 0;
            for (auto *m : {&a, &b}) {
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *name){ return m->symbol(name); };
                if ((m == &b && !register_award_options(sym, error)) ||
                    !gsp_native_register(sym("PRCSLP"), 1, pause, "pause")) return 2;
                if (!empty && tick == 2) wr_word(&m->cpu, sym("SPRCSTR") + eq::display::OID, side ? 0xe11 : 0xe10);
                next = 0;
                if (!gsp_run_until(&m->cpu, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &a) expected = next;
                else if (!gsp_native_find(entry) || !gsp_native_find(entry)->calls || next != expected) return 1;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr, "bars side %u empty %d carry %d tick %u status %08x/%08x\n",
                             side, empty, carry, tick, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if ((tick < 5) != bool(expected)) return 2;
            entry = expected;
        }
    }
    return 0;
}

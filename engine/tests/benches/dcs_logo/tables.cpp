#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
bool register_dcs_logo(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
uint32_t wake, ticks;

int catch_sleep(gsp_t *c)
{
    ticks = c->r[A0];
    wake = gsp_pop(c);
    c->pc = kGspBack;
    return 1;
}
}

int check_tables()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    for (bool falling : {false,true}) for (auto seed : {0u,0x56789abcu,~0u})
        for (unsigned shift : {0u,3u,12u}) for (bool enabled : {false,true}) {
            uint32_t expected_wake = 0;
            for (auto *m : {&a,&b}) {
                if (!m->load_state("ladder.state")) return 2;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *n){ return m->symbol(n); };
                if (m == &b && !register_dcs_logo(sym,error)) return 2;
                if (!gsp_native_register(sym("PRCSLP"),1,catch_sleep,"pause at DCS table completion")) return 2;
                auto &c = m->cpu;
                gsp_set_st(&c, 0x30 | (enabled ? GSP_ST_IE : 0));
                c.c = seed & 1;
                c.r[SP] -= 32*shift;
                c.r[A8] = rd_long(&c,sym("OBJLST"));
                if (!c.r[A8]) return 2;
                // A writable packed image exercises the original's unaligned five-bit fetches.
                const auto image = sym("DCS_BIT_TABLE") - 0x18000;
                for (unsigned bit = 0; bit < 0x18000; bit += 32)
                    wr_long(&c,image+bit,seed^(bit*0x81741u));
                wr_long(&c,c.r[A8]+eq::display::OSAG,image+shift-eq::sys::IROM);
                wr_long(&c,sym("RAND"),seed);
                m->hcount_seed = seed ^ 0x123;
                m->dma[1] = 0x9016;
                m->dma[2] = 0x9234;
                const auto start = sym(falling ? "ATTRACT::loop_it.wake2" : "ATTRACT::NO_BANG.wake");
                ticks = wake = 0;
                if (!gsp_run_until(&c,start,kGspBack)) return m == &a ? 2 : 1;
                if (m == &a) expected_wake = wake;
                if (!wake || ticks != 1 || wake != expected_wake) return 1;
                if (m == &b && (!gsp_native_find(start) || !gsp_native_find(start)->calls)) return 2;
            }
            if (!machine_comparison::same(a,b) || a.fb!=b.fb || !std::equal(a.dma,a.dma+16,b.dma)) {
                std::fprintf(stderr,"DCS %s seed %08x bit %u IE %d ST %08x/%08x\n",
                             falling?"fall":"spin",seed,shift,enabled,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
        }
    return 0;
}

#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game { bool register_special_screens(const Symbols &s); }
namespace {
using namespace wwf;
using namespace game;
bool slept;
int stop_sleep(gsp_t *c) { slept = true; c->pc = kGspBack; return 1; }
int stop_end(gsp_t *c) { slept = false; c->pc = kGspBack; return 1; }

bool prepare(machine::Machine &m, bool cpp)
{
    gsp_native_clear();
    game_ram_bytes = m.ram.data();
    if (!m.load_state("ladder.state")) return false;
    auto sym = [&](const char *n){ return m.symbol(n); };
    std::string error;
    if (cpp && !register_special_screens({sym,error})) return false;
    m.cpu.st_rest &= ~GSP_ST_IE;
    m.cpu.r[A13] = sym("PRCSTR");
    m.cpu.r[A12] = m.cpu.r[A13] + eq::mproc::PRCSIZ - 64;
    return gsp_native_register(sym("PRCSLP"), 1, stop_sleep, "sleep") &&
           gsp_native_register(sym("SUCIDE"), 1, stop_end, "end");
}
}

int check_special_screens()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases = 0;
    const auto queue = a.symbol("PALTRAM");
    for (const char *name : {"INIT_SKIRTS", "CHANGE_SKIRTS", "CHANGE_SKIRTS2"}) {
        const auto entry = a.symbol(name);
        for (unsigned test = 0; test < 32; ++test) {
            uint32_t next[2]{};
            for (auto *m : {&a,&b}) {
                if (!prepare(*m, m == &b)) return 2;
                auto &c = m->cpu;
                m->hcount_seed = 0x1234567u + 1879 * test;
                wr_long(&c, m->symbol("RAND"), 0xf567ac87u * (1 + test));
                wr_word(&c, m->symbol("WHICH_SKIRT_PAL"), test < 16 ? 0 : test % 8);
                for (unsigned i = 0; i < eq::sys::NUMPALT; ++i)
                    wr_word(&c, queue + i * eq::sys::PALTSIZ, test & 1 ? 1 : 0);
                if (entry == m->symbol("INIT_SKIRTS")) {
                    if (!call(&c, entry)) return 2;
                } else {
                    if (!gsp_run_until(&c, entry, kGspBack)) return 2;
                    next[m == &b] = slept ? gsp_pop(&c) : 0;
                }
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
            }
            if (next[0] != next[1] || !machine_comparison::same(a,b)) {
                std::fprintf(stderr, "%s test %u status %08x/%08x\n", name, test, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            ++cases;
            if (!next[0]) continue;
            if (next[0] != a.symbol("SPECIAL::DO_PAL_AGAIN.wake")) return 1;
            for (auto *m : {&a,&b}) {
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                for (unsigned i=0; i<eq::sys::NUMPALT; ++i) wr_word(&c, queue + i*eq::sys::PALTSIZ, 0);
                // PRCSLP restores the process locals, but A0-A2 are scratch on wake.
                c.r[A0] = c.r[A1] = c.r[A2] = 99;
                gsp_native_clear();
                auto sym = [&](const char *n){ return m->symbol(n); };
                if (m == &b && !register_special_screens({sym,error})) return 2;
                gsp_native_register(sym("SUCIDE"), 1, stop_end, "end");
                if (!gsp_run_until(&c, next[0], kGspBack)) return 2;
            }
            if (!machine_comparison::same(a,b)) { std::fprintf(stderr, "skirt retry %u\n",test); return 1; }
        }
    }
    // The retail credit table never requests a background change. Supply one row that does.
    const auto resume = a.symbol("SPECIAL::NO_NEW_BACK.wake");
    for (unsigned test = 0; test < 5; ++test) {
        for (auto *m : {&a,&b}) {
            if (!prepare(*m,m == &b)) return 2;
            auto &c = m->cpu;
            const auto row = m->symbol("SPRCSTR") + eq::mproc::SPRCSIZ;
            c.r[A2] = m->symbol("__blk1130#SETUP_LINE");
            if (!call(&c,m->symbol("setup_message"))) return 2;
            c.r[A8] = row;
            c.r[A10] = eq::game::TYPTEXT;
            wr_long(&c, row - 32, test & 1 ? 120 : 32);
            wr_long(&c, row, test == 4 ? ~0u : rd_long(&c,m->symbol("TEXT_LIST")));
            wr_long(&c, row + 32, test & 2 ? m->symbol("hstd_mod") : 0);
            wr_long(&c, row + 64, 42);
            wr_long(&c,c.r[A12],kGspBack);
            if (!gsp_run_until(&c, resume, kGspBack)) return 2;
            if (test < 4 && (!slept || gsp_pop(&c) != resume)) return 1;
            if (m == &b && !gsp_native_find(resume)->calls) return 2;
        }
        if (!machine_comparison::same(a,b)) {
            std::fprintf(stderr, "ending line %u status %08x/%08x\n",test,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u ending credit and skirt palette cases match\n", cases);
    return 0;
}

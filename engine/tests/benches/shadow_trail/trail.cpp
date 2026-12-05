#include "../machine_compare.h"
#include "../process_pool.h"

namespace wwf::game {
bool register_shadow_trail(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
uint32_t wake;
int paused(gsp_t *c) { wake = gsp_pop(c); c->pc = kGspBack; return 1; }
int ended(gsp_t *c) { wake = 0; c->pc = kGspBack; return 1; }

template<class Prepare>
int compare_step(machine::Machine &a, machine::Machine &b, uint32_t &entry, Prepare prepare)
{
    uint32_t expected = 0;
    for (auto *m : {&a, &b}) {
        gsp_native_clear();
        game_ram_bytes = m->ram.data();
        auto sym = [&](const char *name){ return m->symbol(name); };
        std::string error;
        if ((m == &b && !register_shadow_trail(sym, error)) ||
            !gsp_native_register(sym("PRCSLP"), 1, paused, "pause") ||
            !gsp_native_register(sym("SUCIDE"), 1, ended, "end")) return 2;
        prepare(*m);
        if (!gsp_run_until(&m->cpu, entry, kGspBack)) return m == &a ? 2 : 1;
        if (m == &a) expected = wake;
        else if (!gsp_native_find(entry) || !gsp_native_find(entry)->calls || wake != expected) return 1;
    }
    if (!machine_comparison::same(a,b)) {
        std::fprintf(stderr, "shadow entry %08x status %08x/%08x\n", entry, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
        return 1;
    }
    entry = expected;
    return 0;
}

bool reset(machine::Machine &m)
{
    if (!m.load_state("ladder.state")) return false;
    game_ram_bytes = m.ram.data();
    m.cpu.st_rest &= ~GSP_ST_IE;
    return true;
}
} // namespace

int check_trail()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (unsigned pieces : {1u, 2u, 5u}) for (unsigned interval : {0u, 1u, 7u, 0xffffu}) {
        for (auto *m : {&a, &b}) {
            if (!reset(*m)) return 2;
            auto &c = m->cpu;
            process_bench::reset(&c, m->symbol("PRCSTR"), m->symbol("FREE"), m->symbol("ACTIVE"));
            c.r[A8] = c.r[SP] - 0x2000;
            c.r[A11] = m->symbol("SPRCSTR");
            const auto image = c.r[SP] - 0x1800;
            wr_long(&c, c.r[A11] + P::CUR_FRAME, image);
            wr_word(&c, image + eq::sys::IPCOUNT, pieces);
            wr_word(&c, c.r[A8] + 32, interval);
        }
        auto entry = a.symbol("shadow_gen");
        for (unsigned i = 0; i < 3; ++i) {
            int result = compare_step(a, b, entry, [&](auto &m){
                auto &c = m.cpu;
                wr_long(&c, c.r[A11] + P::SHADTRAIL_PROC, i < 2 ? c.r[A13] : 0);
                if (i == 1) wr_word(&c, rd_long(&c, c.r[A11] + P::CUR_FRAME) + eq::sys::IPCOUNT, 2);
            });
            if (result) return result;
            if (bool(entry) != (i < 2)) return 2;
        }
    }
    for (unsigned flags : {0u, eq::display::M_FLIPH, eq::display::M_FLIPV, eq::display::M_FLIPH | eq::display::M_FLIPV})
        for (unsigned lifetime : {0u, 1u, 7u, 0xffffu}) for (bool below : {false,true}) {
            for (auto *m : {&a, &b}) {
                if (!reset(*m)) return 2;
                auto &c = m->cpu;
                c.r[A12] = c.r[SP] - 0x1000;
                c.r[A8] = c.r[SP] - 0x2000;
                c.r[A10] = m->symbol("flash1");
                c.r[A11] = m->symbol("SPRCSTR");
                c.r[A13] = m->symbol("PRCSTR");
                wr_long(&c, c.r[A8], rd_long(&c, c.r[A10] + eq::sys::ICMAP));
                wr_word(&c, c.r[A8] + 48, lifetime);
                wr_long(&c, c.r[A11] + P::OBJ_XPOS, 0x12345678);
                wr_word(&c, c.r[A11] + P::OBJ_ZPOSINT, below ? 0x8003 : 123);
                wr_word(&c, c.r[A11] + P::OBJ_YPOSINT, below ? 0xfffa : 4);
                wr_long(&c, c.r[A11] + P::OBJ_PRIORITY, 0xaced0077);
                wr_word(&c, c.r[A11] + P::OBJ_CONTROL, flags);
            }
            auto entry = a.symbol("shadow_proc");
            for (unsigned tick = 0; tick < 3; ++tick) {
                int result = compare_step(a, b, entry, [&](auto &m){
                    if (tick == 1) {
                        // The owner moved during the first sleep. Display still uses the captured image and position.
                        wr_long(&m.cpu, m.cpu.r[A11] + P::OBJ_XPOS, 0x77770000);
                        for (int r = A0; r <= A4; ++r) m.cpu.r[r] = r;
                    }
                });
                if (result) return result;
                if (bool(entry) != (tick < 2)) return 2;
            }
        }
    return 0;
}

#include "../machine_compare.h"
#include "../process_pool.h"

namespace wwf::game {
bool register_arena_flashes(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
uint32_t wake;
int stop_sleep(gsp_t *c)
{
    wake = gsp_pop(c);
    c->pc = kGspBack;
    return 1;
}
int stop_dead(gsp_t *c)
{
    wake = 0;
    c->pc = kGspBack;
    return 1;
}
}

int check_high_camera()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    constexpr uint32_t edge = 0u - (105u << 16);
    for (auto height : {edge - 1, edge, edge + 1, 0x80000000u, 0x7fffffffu}) for (bool busy : {false, true}) {
        for (auto *m : {&a, &b}) {
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes = m->ram.data();
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            process_bench::reset(&c, m->symbol("PRCSTR"), m->symbol("FREE"), m->symbol("ACTIVE"));
            wr_word(&c, m->symbol("FLASH_FLAG"), busy);
        }
        auto entry = a.symbol("maybe_do_flashes");
        for (unsigned step = 0; entry && step < 7; ++step) {
            uint32_t expected_wake = 0;
            for (auto *m : {&a, &b}) {
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *name){ return m->symbol(name); };
                auto &c = m->cpu;
                wr_long(&c, sym("WORLDTLY"), height);
                wr_word(&c, sym("reduce_bog"), step >= 4 ? 1 : 0);
                if ((m == &b && !register_arena_flashes(sym, error)) ||
                    !gsp_native_register(sym("PRCSLP"), 1, stop_sleep, "pause") ||
                    !gsp_native_register(sym("SUCIDE"), 1, stop_dead, "finished")) return 2;
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &a) expected_wake = wake;
                else if (wake != expected_wake || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "height %08x busy %d step %u status %08x/%08x\n", height, busy, step,
                             gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            entry = expected_wake;
        }
        if (entry) return 2;
    }
    return 0;
}

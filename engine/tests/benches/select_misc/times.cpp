#include "../machine_compare.h"
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_select_misc(const SymbolLookup &, std::string &);
}

// STORE_MATCH_TIME, calc_match_time_1 and calc_match_time_2: the timers table, the packed BCD time and the
// 50000 cap. Each case runs the original routine and the C++ entry from the same RAM.
int check_times()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto initial = a.ram;
    unsigned cases = 0;
    const auto run = [&](const char *entry, unsigned team, unsigned slot, uint32_t round, uint32_t match,
                         uint32_t fraction, uint32_t start, uint32_t end, uint32_t timer) {
        for (auto *m : {&a, &b}) {
            m->ram = initial;
            game_ram_bytes = m->ram.data();
            auto &c = m->cpu;
            auto sym = [&](const char *n) { return m->symbol(n); };
            gsp_native_clear();
            gsp_set_st(&c, 0x30);
            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x51a00000u + i;
            c.r[SP] = eq::sys::STCKST;
            const auto fighter = sym("SPRCSTR");
            c.r[A10] = fighter;
            c.r[A1] = round;
            wr_word(&c, fighter + P::PLYRNUM, slot);
            wr_word(&c, fighter + P::PLYR_SIDE, team);
            wr_word(&c, sym("match_time"), match);
            wr_word(&c, sym("match_time") + 32, fraction);
            wr_word(&c, sym("round_start_time"), start);
            wr_word(&c, sym("round_end_time"), end);
            for (unsigned i = 0; i < 4; ++i) wr_word(&c, sym("MATCH_TIMERS") + i * 32, 0);
            wr_word(&c, sym("MATCH_TIMERS") + slot * 32, timer);
            if (m == &b && !register_select_misc(sym, error)) return false;
            if (!call(&c, sym(entry))) return false;
        }
        return machine_comparison::same(a, b) && a.cmos == b.cmos;
    };
    struct Case {
        const char *entry;
        unsigned team, slot;
        uint32_t round, match, fraction, start, end, timer;
    };
    const Case cases_to_run[] = {
        {"STORE_MATCH_TIME", 0, 0, 0, 0, 0, 0, 0, 0},
        {"STORE_MATCH_TIME", 1, 1, 1, 0, 0, 0, 0, 0},
        {"STORE_MATCH_TIME", 1, 1, 0x1234, 0, 0, 0, 0, 0},
        {"STORE_MATCH_TIME", 1, 1, 0xFFFF, 0, 0, 0, 0, 0},
        {"STORE_MATCH_TIME", 2, 0, 0x55, 0, 0, 0, 0, 0},
        {"STORE_MATCH_TIME", 3, 1, 0x55, 0, 0, 0, 0, 0},
        {"calc_match_time_1", 0, 0, 0x0000, 0x0000, 0, 0x100, 0x100, 0},
        {"calc_match_time_1", 1, 1, 0x0102, 0x0102, 50, 0x100, 0x200, 0},
        {"calc_match_time_1", 0, 1, 0x5959, 0x1234, 99, 0x200, 0x100, 0},
        {"calc_match_time_1", 1, 0, 0xFFFF, 0xFFFF, 0x64, 0, 0xFFFF, 0},
        {"calc_match_time_2", 0, 0, 0, 0x0000, 0, 0x100, 0x100, 0},
        {"calc_match_time_2", 1, 1, 0x0102, 0x0203, 50, 0x100, 0x200, 100},
        {"calc_match_time_2", 0, 1, 0x1234, 0x2345, 99, 0x200, 0x100, 40000},
        {"calc_match_time_2", 1, 0, 500, 0x0101, 10, 0, 0x1000, 49999},
        {"calc_match_time_2", 1, 0, 500, 0x0101, 10, 0, 0x1000, 0x7fff},
        {"calc_match_time_2", 2, 0, 500, 0x0101, 10, 0, 0x1000, 40000},
    };
    for (const auto &one : cases_to_run) {
        if (!run(one.entry, one.team, one.slot, one.round, one.match, one.fraction, one.start, one.end, one.timer)) {
            std::fprintf(stderr, "%s team %u slot %u round %x match %x fraction %x start %x end %x timer %x: "
                                 "ST %08x/%08x\n",
                         one.entry, one.team, one.slot, one.round, one.match, one.fraction, one.start, one.end,
                         one.timer, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u match-time stores and round-time reckonings matched the original\n", cases);
    return 0;
}

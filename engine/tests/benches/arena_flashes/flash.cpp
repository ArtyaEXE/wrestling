#include "../process_pool.h"
#include "machine/machine.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_arena_flashes(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace wwf::game;
struct Events {
    std::vector<process_bench::Child> created;
    std::vector<uint32_t> waits;
    std::vector<uint32_t> rolls;
    unsigned chance;
};
Events *events;
int percent_stub(gsp_t *c)
{
    events->rolls.push_back(c->r[A0]);
    c->c = events->chance == 1;
    c->z = events->chance == 2;
    return returns(c);
}
} // namespace

int check_flash()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *n) { return m.symbol(n); };
    const auto series = sym("SET_GAME_FLASHES"), getprc = sym("GETPRC"), percent = sym("RNDPER");
    const auto sleep = sym("PRCSLP"), die = sym("SUCIDE");
    const auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                  [&](const auto &x) { return x.start <= series && series < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    auto &c = m.cpu;
    const auto blank = c;
    unsigned cases = 0;
    for (auto addr : {sym("START_FLASHES"), sym("START_HI_FLASHES"), series})
        for (unsigned pos : {0x19bfffu, 0x19c000u, 0x19c001u})
            for (unsigned status : {1u, 3u}) for (unsigned gate : {0u, 1u, 2u})
                for (unsigned speed : {500u, 1000u}) for (unsigned opponents : {1u, 2u})
                    for (unsigned chance : {0u, 1u, 2u}) for (unsigned seed : {42u, 93u}) {
                        Events expected{};
                        uint32_t expected_flag{}, expected_random{}, expected_end{};
                        for (bool cpp : {false, true}) {
                            Events observed{{}, {}, {}, chance};
                            events = &observed;
                            gsp_native_clear();
                            if (cpp && !game::register_arena_flashes(sym, error)) return 2;
                            if (!gsp_native_register(percent, 1, percent_stub, "controlled RNDPER")) return 2;
                            c = blank;
                            process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
                            c.r[game::SP] = 0x01278000;
                            gsp_set_st(&c, 0x30);
                            gsp_push(&c, kGspBack);
                            c.r[game::A8] = 5;
                            c.r[game::A9] = speed;
                            game::wr_word(&c, sym("PSTATUS"), status);
                            game::wr_long(&c, sym("WORLDTLY"), pos);
                            game::wr_word(&c, sym("FLASH_FLAG"), gate == 1);
                            game::wr_word(&c, sym("reduce_bog"), gate == 2);
                            game::wr_word(&c, sym("NUM_OPPS"), opponents);
                            m.hcount_seed = seed;
                            c.pc = addr;
                            c.budget = 10000;
                            for (unsigned n = 0; n < 100 && c.pc != kGspBack && c.pc != die && !c.stop; ++n) {
                                if (c.pc == sleep) {
                                    observed.waits.push_back(c.r[game::A0]);
                                    c.pc = gsp_pop(&c);
                                } else if (c.pc == getprc) {
                                    if (!gsp_run_until(&c, getprc, rd_long(&c, c.r[SP]))) return 2;
                                } else if (c.pc == percent) percent_stub(&c);
                                else if (mod->start <= c.pc && c.pc < mod->end) mod->fn(&c);
                                else return 2;
                            }
                            observed.created = process_bench::children(&c, sym("ACTIVE"));
                            const auto flag = game::rd_word(&c, sym("FLASH_FLAG"));
                            if (c.stop || (c.pc != kGspBack && c.pc != die)) return 1;
                            if (!cpp) {
                                expected = std::move(observed);
                                expected_flag = flag;
                                expected_random = m.hcount_seed;
                                expected_end = c.pc;
                            } else if (!gsp_native_find(addr)->calls || observed.created != expected.created ||
                                       observed.waits != expected.waits || observed.rolls != expected.rolls ||
                                       m.hcount_seed != expected_random ||
                                       flag != expected_flag || c.pc != expected_end) {
                                std::fprintf(stderr, "flash series mismatch: entry=%x pos=%x status=%u gate=%u chance=%u seed=%u\n",
                                             addr, pos, status, gate, chance, seed);
                                return 1;
                            }
                        }
                        ++cases;
                    }
    std::printf("%u flash series matched through every creation, sleep and exit\n", cases);
    return 0;
}

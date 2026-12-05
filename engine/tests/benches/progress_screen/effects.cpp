#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <array>
#include <vector>
namespace wwf::game
{
bool register_ladder(const native::SymbolLookup &, std::string &);
}
int check_effects()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules, [&](auto &x) {
        return x.start <= sym("SHAKE_MY_WORLD") && sym("SHAKE_MY_WORLD") < x.end;
    });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    auto segment = [&] {
        for (unsigned i = 0; i < 100 && c.pc >= mod->start && c.pc < mod->end && !c.stop; i++)
            mod->fn(&c);
    };
    unsigned count = 0;
    for (auto addr : {sym("SHAKE_MY_WORLD"), 0xff9ab7f0u})
        for (unsigned offset : {0u, 0xffff0001u, 0x1234ffffu})
            for (unsigned delay : {0u, 2u, 0xffffu})
                for (unsigned seed = 0; seed < 12; seed++) {
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x51);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x1234056u + r * 17u;
                    c.r[8] = 0x01263000;
                    c.r[12] = 0x01230000;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, 0xf0000030u);
                    gsp_wr(&c, c.r[8], 32, offset);
                    gsp_wr(&c, c.r[8] + 32, 32, delay);
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    gsp_wr(&c, c.r[15], 32, kGspBack);
                    m.hcount_seed = seed;
                    c.pc = addr;
                    c.budget = 10000;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<std::array<uint32_t, 5>> &ticks) {
                        for (int tick = 0; tick < 128; ++tick) {
                            segment();
                            const auto target = c.pc;
                            if (c.stop || (target != sym("PRCSLP") && target != sym("SUCIDE"))) return false;
                            const auto wake = target == sym("PRCSLP") ? gsp_pop(&c) : 0;
                            ticks.push_back({target, wake, wake ? c.r[0] : 0, c.r[8], game::rd_long(&c, sym("SCREEN_SHAKE"))});
                            if (c.r[15] != initial.r[15]) return false;
                            if (target == sym("SUCIDE")) return true;
                            if (wake != 0xff9ab7f0u) return false;
                            c.pc = wake;
                        }
                        return false;
                    };
                    // Terminate the custom table after its first offset and delay.
                    game::wr_long(&c, initial.r[8] + 64, 0);
                    ram = m.ram;
                    gsp_native_clear();
                    std::vector<std::array<uint32_t, 5>> want, actual;
                    if (!run(want)) return 2;
                    const auto expected = m.ram;
                    const auto wanted_seed = m.hcount_seed;
                    std::copy(ram.begin(), ram.end(), m.ram.begin());
                    c = initial;
                    m.hcount_seed = seed;
                    if (!game::register_ladder(sym, error)) return 2;
                    if (!run(actual) || !gsp_native_find(addr)->calls || actual != want ||
                        m.ram != expected || m.hcount_seed != wanted_seed) {
                        std::fprintf(stderr, "shake mismatch: entry=%x offset=%x delay=%x seed=%u\n", addr, offset, delay, seed);
                        return 1;
                    }
                    count++;
                }
    printf("%u shake processes matched RAM, delays and cursor through the final cleared offset\n",
           count);
    gsp_native_clear();
    if (!native::register_all(sym, error)) return 2;
    const int registered = wwf::game::native_count();
    for (bool refresh : {false, true}) for (unsigned seed = 0; seed < 16; ++seed) {
        std::vector<uint8_t> original;
        uint32_t random = 0, wait = 0;
        for (bool cpp : {false, true}) {
            if (!m.load_state("ladder.state")) return 2;
            wwf::game::set_native_count(cpp ? registered : 0);
            c.st_rest &= ~GSP_ST_IE;
            c.r[game::A13] = game::rd_long(&c, sym("process_ptrs"));
            m.hcount_seed = seed;
            const auto sp = c.r[game::SP];
            if (refresh) {
                if (!gsp_run_until(&c, sym("DO_SET_IMAGE_AND_FLASH"), sym("PRCLSP")) ||
                    c.r[game::A7] != sym("DO_SET_IMAGE_AND_FLASH")) return 1;
            } else if (!gsp_call(&c, sym("SET_IMAGE_AND_FLASH"))) return 1;
            if (c.r[game::SP] != sp) return 1;
            auto ram = m.ram;
            const auto end = (sp - machine::kRamBase) / 8;
            std::fill(ram.begin() + end - 1024, ram.begin() + end, 0);
            if (!cpp) {
                original = std::move(ram);
                random = m.hcount_seed;
                wait = c.r[game::A0];
            } else if (original != ram || random != m.hcount_seed || (refresh && wait != c.r[game::A0])) {
                printf("flash mismatch: refresh=%d seed=%u\n", refresh, seed);
                return 1;
            }
        }
    }
    puts("32 ladder image updates match through return or refresh sleep");
    return 0;
}

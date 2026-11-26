#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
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
    for (auto addr : {sym("SHAKE_MY_WORLD"), sym("SHAKE_IT_BABY"), 0xff9ab7f0u})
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
                    gsp_native_clear();
                    segment();
                    auto wanted = c;
                    auto wanted_seed = m.hcount_seed;
                    auto expected = m.ram;
                    std::copy(ram.begin(), ram.end(), m.ram.begin());
                    c = initial;
                    m.hcount_seed = seed;
                    if (!game::register_ladder(sym, error)) {
                        puts(error.c_str());
                        return 2;
                    }
                    segment();
                    if (!gsp_native_find(addr)->calls || c.pc != wanted.pc || c.stop || wanted.stop ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted) ||
                        m.ram != expected || m.hcount_seed != wanted_seed) {
                        printf("addr %x offset=%x delay=%x seed=%u pc=%08x/%08x st=%08x/%08x ram=%d RNG=%d\n",
                               addr, offset, delay, seed, c.pc, wanted.pc, gsp_get_st(&c), gsp_get_st(&wanted),
                               m.ram == expected, m.hcount_seed == wanted_seed);
                        for (int r = 0; r < 32; r++)
                            if (c.r[r] != wanted.r[r]) printf("r%d %08x/%08x\n", r, c.r[r], wanted.r[r]);
                        return 1;
                    }
                    count++;
                }
    printf("%u shake states at 3 entries match RAM, all registers, flags, HCOUNT sequence and next external PC\n",
           count);
    gsp_native_clear();
    if (!native::register_all(sym, error)) return 2;
    const int registered = gsp_native_count;
    for (bool refresh : {false, true}) for (unsigned seed = 0; seed < 16; ++seed) {
        std::vector<uint8_t> original;
        uint32_t random = 0, wait = 0;
        for (bool cpp : {false, true}) {
            if (!m.load_state("ladder.state")) return 2;
            gsp_native_count = cpp ? registered : 0;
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

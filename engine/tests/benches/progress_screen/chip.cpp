#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
namespace wwf::game
{
bool register_ladder(const native::SymbolLookup &, std::string &);
}
int check_chip()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    const auto entry = sym("MOVE_BITS"), sleep = sym("PRCLSP"), dead = sym("SUCIDE");
    auto &c = m.cpu;
    const auto *mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                   [&](auto &a) { return a.start <= entry && entry < a.end; });
    if (mod == gsp_modules + gsp_nmodules || !sleep || !dead) return 2;
    constexpr uint32_t proc = 0x01200000, block = proc + 0x1000, anim = proc + 0x2000, img = proc + 0x3000;
    unsigned n = 0, kills = 0;
    for (uint32_t y : {0xff0000u - 1, 0xff0000u, 0xff0000u + 1, 0u, 0xffffffffu, 0x80000000u})
        for (uint32_t delay : {0u, 1u, 2u, 0x8000u, 0xffffu})
            for (unsigned jumps : {0u, 1u, 2u})
                for (uint32_t velocity : {0x4567u, 0xfffeacdeu}) {
                    std::fill(m.ram.begin(), m.ram.end(), 0x91);
                    c.fs[0] = 16;
                    c.fe[0] = 1;
                    c.fs[1] = 32;
                    c.fe[1] = 0;
                    c.r[13] = proc;
                    c.r[15] = proc + 0x4000;
                    c.r[12] = c.r[15];
                    c.r[11] = velocity;
                    c.r[10] = 0xffffbfffu;
                    c.r[9] = velocity;
                    c.r[8] = y - (velocity + 0x5000u);
                    c.r[7] = 0x76543210;
                    c.pc = entry;
                    c.stop = 0;
                    c.budget = 10000;
                    gsp_wr(&c, proc + 0x120, 32, block);
                    gsp_wr(&c, proc + 0x140, 32, anim);
                    gsp_wr(&c, proc + 0x160, 16, delay);
                    uint32_t a = anim;
                    for (unsigned i = 0; i < jumps; i++) {
                        gsp_wr(&c, a, 16, 0x8001u + i);
                        gsp_wr(&c, a + 16, 32, a + 0x100);
                        a += 0x100;
                    }
                    gsp_wr(&c, a, 16, 7);
                    gsp_wr(&c, a + 16, 32, img);
                    gsp_wr(&c, img + 0x40, 32, 0x16273445);
                    const auto init = c;
                    const auto ram = m.ram;
                    gsp_native_clear();
                    mod->fn(&c);
                    const auto ref = c;
                    const auto expected = m.ram;
                    std::copy(ram.begin(), ram.end(), m.ram.begin());
                    c = init;
                    if (!game::register_ladder(sym, error)) return 2;
                    mod->fn(&c);
                    bool ok = gsp_native_find(entry)->calls == 1 && ref.pc == c.pc && !c.stop && !ref.stop &&
                              m.ram == expected;
                    ok = ok && c.pc == (static_cast<int32_t>(y) >= 0xff0000 ? dead : sleep) &&
                         ref.r[0] == c.r[0] && ref.r[15] == c.r[15];
                    for (int r = 7; r <= 13; r++)
                        ok = ok && ref.r[r] == c.r[r];
                    if (!ok) {
                        printf("case %u failed: y=%08x delay=%u jumps=%u velocity=%08x PC %08x vs %08x\n", n, y,
                               delay, jumps, velocity, ref.pc, c.pc);
                        return 1;
                    }
                    kills += c.pc == dead;
                    ++n;
                }
    printf("%u/%u ticks match full RAM, scheduler destination, sleep/death arguments and process registers; %u "
           "sleeps, %u deaths\n",
           n, n, n - kills, kills);
    return 0;
}

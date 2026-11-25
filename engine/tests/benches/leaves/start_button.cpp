#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_wrestle_leaves(const native::SymbolLookup &, std::string &);
}
int check_start_button()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    auto blank = c;
    unsigned count = 0;
    for (auto addr : {sym("get_start_cur"), sym("get_start_down"), sym("get_stick_val_cur"),
                      sym("get_stick_val_down"), sym("get_stick_val_up")})
        for (unsigned player : {0u, 1u})
            for (unsigned word : {0u, 1u, 2u, 8u, 0x1fu, 0x8000u, 0xffffu})
                for (unsigned seed : {0u, 1u, 2u})
                    for (unsigned flags : {0x30u, 0xf0000030u}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        gsp_set_st(&c, flags);
                        for (int i = 0; i < 32; i++)
                            c.r[i] = 0x1234500u + i * 127;
                        c.r[15] = 0x01278000;
                        gsp_push(&c, kGspBack);
                        c.r[0] = player;
                        const uint32_t sw[] = {sym("switches_cur"), sym("switches_down"), sym("switches_up")};
                        for (unsigned j = 0; j < 3; j++)
                            for (unsigned k = 0; k < 8; k++)
                                gsp_wr(&c, sw[j] + 16 * k, 16,
                                       (word << ((j + seed) % 3)) ^ ((k + (j + seed) * 3) * 0x1129));
                        auto offsets = (addr == sym("get_start_cur") || addr == sym("get_start_down"))
                                           ? sym("start_offs")
                                           : sym("joy_offs");
                        auto switches = addr == sym("get_start_cur") || addr == sym("get_stick_val_cur") ? sw[0]
                                        : addr == sym("get_stick_val_up")                                ? sw[2]
                                                                                                         : sw[1];
                        // Start offsets address bits in the packed input words; write the unaligned field last.
                        gsp_wr(&c, switches + gsp_ld(&c, offsets + player * 16, 0), 16, word);
                        c.pc = addr;
                        c.budget = 1000;
                        auto initial = c;
                        auto ram = m.ram;
                        auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                                [&](auto &x) { return x.start <= addr && addr < x.end; });
                        if (mod == gsp_modules + gsp_nmodules) return 2;
                        gsp_native_clear();
                        mod->fn(&c);
                        if (c.pc != kGspBack || c.stop) return 2;
                        auto wanted = c;
                        auto expected = m.ram;
                        c = initial;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        if (!game::register_wrestle_leaves(sym, error)) return 2;
                        mod->fn(&c);
                        if (!gsp_native_find(addr)->calls || c.pc != wanted.pc || m.ram != expected ||
                            std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x player=%u word=%x seed=%u inputflags=%x result=%x/%x "
                                   "flags=%x/%x\n",
                                   addr, player, word, seed, flags, c.r[0], wanted.r[0], gsp_get_st(&c),
                                   gsp_get_st(&wanted));
                            return 1;
                        }
                        count++;
                    }
    printf("%u original and C++ packed switch reads match\n", count);
    return 0;
}

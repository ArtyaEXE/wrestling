#include "game/dirq.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

int check_switches()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    const auto words = sym("PRCSTR"), bottom = sym("swstackbot"), stack = sym("swstack_p");
    auto &c = m.cpu;
    const auto initial = c;
    unsigned count = 0;
    for (auto state : {1u, 0xffffu})
        for (auto coins : {0u, 0xffffu, 0xffefu, 0x100u, 0x2020u})
            for (auto dip : {0u, 1u})
                for (auto previous : {0u, ~0u, 0x8f0f1234u})
                    for (auto older : {0x7fffffffu, ~0u, 0x0100ffffu})
                        for (auto space : {0u, 1u, 2u, 16u}) {
                            std::vector<uint8_t> ram;
                            std::array<uint32_t, 32> regs;
                            uint32_t status = 0, noise = 0;
                            for (bool cpp : {false, true}) {
                                c = initial;
                                gsp_native_clear();
                                if (cpp && !register_frame_interrupt(sym, error)) return 2;
                                std::fill(m.ram.begin(), m.ram.end(), 0x35);
                                gsp_set_st(&c, 0xf0000030u);
                                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xff00a0u + 13 * i;
                                c.r[SP] = eq::sys::STCKST;
                                wr_word(&c, sym("GAMSTATE"), state);
                                wr_long(&c, sym("_dipswitch_addr"), words);
                                wr_long(&c, sym("_coin_addr"), words + 16);
                                wr_long(&c, sym("_switch_addr"), words + 32);
                                // HCOUNT advances on reads. This also checks the otherwise discarded secondary input.
                                wr_long(&c, sym("_switch2_addr"), eq::gsp::HCOUNT);
                                wr_word(&c, words, dip);
                                wr_word(&c, words + 16, coins);
                                wr_word(&c, words + 32, 0x315a);
                                wr_long(&c, sym("swtemp1"), previous);
                                wr_long(&c, sym("swtemp2"), older);
                                wr_long(&c, stack, bottom + 16 * space);
                                m.hcount_seed = 42;
                                if (!gsp_call(&c, sym("switch_stack"))) return 2;
                                if (!cpp) {
                                    ram = m.ram;
                                    std::copy_n(c.r, 32, regs.begin());
                                    status = gsp_get_st(&c);
                                    noise = m.hcount_seed;
                                } else if (ram != m.ram || !std::equal(regs.begin(), regs.end(), c.r) ||
                                           status != gsp_get_st(&c) || noise != m.hcount_seed) {
                                    std::fprintf(stderr, "switches state=%x coins=%x dip=%x previous=%x older=%x capacity=%u RAM=%d flags=%x/%x\n",
                                                 state, coins, dip, previous, older, space, ram == m.ram, status, gsp_get_st(&c));
                                    return 1;
                                }
                            }
                            ++count;
                        }
    std::printf("%u switch samples match debounce, event ordering, partial batches and board reads\n", count);
    return 0;
}

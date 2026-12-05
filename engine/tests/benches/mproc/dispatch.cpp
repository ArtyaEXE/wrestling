#include "../machine_compare.h"
#include "game/mproc.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
struct Boundary {
    std::array<uint32_t, 32> regs;
    std::vector<uint8_t> ram;
    uint32_t flags, pc;
    bool operator==(const Boundary &b) const { return regs == b.regs && ram == b.ram && flags == b.flags && pc == b.pc; }
};
}

int check_dispatch()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    const auto sym = [&](const char *s) { return m.symbol(s); };
    const auto objects = sym("OBJLST"), active = sym("ACTIVE"), process = sym("PRCSTR"), timer = sym("dirqtimer");
    const auto wait = sym("__blk2#lp2");
    auto &c = m.cpu;
    const auto initial = c;
    unsigned count = 0;
    // Include identical keys at different addresses and equal Z with both orders of signed Y.
    const std::array<int, 4> z = {-2, 3, -2, -2}, y = {-20, 1, 17, -20};
    std::array<unsigned, 4> order = {0, 1, 2, 3};
    do {
        for (unsigned length : {0u, 1u, 4u})
            for (unsigned sleep : {0u, 1u, 2u}) {
                std::array<Boundary, 2> expected;
                for (bool cpp : {false, true}) {
                    c = initial;
                    gsp_native_clear();
                    if (cpp && !register_process_lifecycle(sym, error)) return 2;
                    std::fill(m.ram.begin(), m.ram.end(), 0);
                    if (cpp && (!m.bind_process_pool(error) || !m.bind_object_pool(error))) return 2;
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12345000u + i;
                    gsp_set_st(&c, 0xf0000030u);
                    c.r[SP] = eq::sys::STCKST;
                    gsp_push(&c, kGspBack);
                    auto prev = objects;
                    for (unsigned i = 0; i < length; ++i) {
                        const auto id = order[i], node = sym("OBJSTR") + id * eq::display::OBSIZ;
                        wr_long(&c, prev, node);
                        wr_word(&c, node + eq::display::OZPOS, z[id]);
                        wr_word(&c, node + eq::display::OYPOS, y[id]);
                        prev = node;
                    }
                    wr_long(&c, active, sleep ? process : 0);
                    wr_word(&c, process + eq::mproc::PTIME, sleep);
                    wr_long(&c, process + eq::mproc::PWAKE, kGspBack);
                    wr_word(&c, timer, 8);
                    wr_word(&c, sym("playtimer"), 19);
                    c.pc = sym("process_dispatch");
                    gsp_run(&c, 2000);
                    if (c.pc != wait || c.stop || rd_word(&c, timer)) return 1;
                    for (unsigned phase = 0; phase < 2; ++phase) {
                        if (phase) {
                            wr_word(&c, timer, 1);
                            if (!gsp_run_until(&c, c.pc, kGspBack)) return 2;
                        }
                        Boundary actual{};
                        std::copy_n(c.r, 32, actual.regs.begin());
                        actual.flags = gsp_get_st(&c);
                        actual.pc = c.pc;
                        actual.ram = machine_comparison::ram_image(m);
                        const auto sp = (c.r[SP] - machine::kRamBase) / 8;
                        std::fill(actual.ram.begin() + sp - 64, actual.ram.begin() + sp, 0);
                        if (!cpp) expected[phase] = std::move(actual);
                        else if (!(actual == expected[phase])) {
                            std::fprintf(stderr, "dispatch len=%u order=%u%u%u%u sleep=%u phase=%u RAM=%d flags=%x/%x\n",
                                         length, order[0], order[1], order[2], order[3], sleep, phase,
                                         actual.ram == expected[phase].ram, actual.flags, expected[phase].flags);
                            return 1;
                        }
                    }
                }
                ++count;
            }
    } while (std::next_permutation(order.begin(), order.end()));
    std::printf("%u dispatch cases match stable Z/Y order, registers and RAM before and after the display interrupt\n", count);
    return 0;
}

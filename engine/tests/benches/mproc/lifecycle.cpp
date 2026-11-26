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
std::vector<std::array<uint32_t, 3>> errors;
int observe_error(gsp_t *c)
{
    errors.push_back({c->r[A1], c->r[A2], c->r[SP]});
    return 0;
}
}

int check_lifecycle()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::mproc;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto initial = c;
    const auto active = sym("ACTIVE"), first = sym("PRCSTR"), special = sym("SPRCSTR");
    const std::array<uint32_t, 3> slots = {first, special, first + P::PRCSIZ};
    unsigned cases = 0;
    for (const std::string name : {"prcd1", "PRCLSP", "PRCSLP", "SUCIDE"})
        for (unsigned length = 0; length <= slots.size(); ++length)
            for (unsigned current = 0; current < 4; ++current)
                for (unsigned ticks : {0u, 1u, 2u, 0x7fffu, 0x8000u}) {
                    std::array<uint32_t, 32> expected_regs;
                    std::vector<uint8_t> expected_ram;
                    decltype(errors) expected_errors;
                    uint32_t expected_flags = 0;
                    for (bool cpp : {false, true}) {
                        c = initial;
                        gsp_native_clear();
                        if ((cpp && !register_process_lifecycle(sym, error)) ||
                            !gsp_native_register(sym("ERRORLOG"), 1, observe_error, "record process errors")) return 2;
                        errors.clear();
                        std::fill(m.ram.begin(), m.ram.end(), 0);
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x987650u + i * 33;
                        gsp_set_st(&c, current & 1 ? 0xf0000030u : 0x30u);
                        c.r[SP] = eq::sys::STCKST;
                        gsp_push(&c, kGspBack);
                        wr_long(&c, active, length ? first : 0);
                        wr_long(&c, sym("SFREE"), special + P::SPRCSIZ);
                        wr_long(&c, sym("FREE"), first + 3 * P::PRCSIZ);
                        for (unsigned i = 0; i < length; ++i) {
                            auto slot = slots[i];
                            wr_long(&c, slot, i + 1 < length ? slots[i + 1] : 0);
                            wr_word(&c, slot + P::PTIME, i == 2 ? 1 : ticks);
                            for (unsigned j = 0; j < 6; ++j)
                                wr_long(&c, slot + P::PSPTR + j * 32, (j == 5) ? kGspBack : slot + i + j * 77);
                        }
                        c.r[A13] = !current ? active : slots[current - 1];
                        if (!current && name != "prcd1") c.r[A13] = first + 5 * P::PRCSIZ;
                        c.r[A0] = ticks;
                        if (name == "PRCSLP") gsp_push(&c, sym("KILL"));
                        if (!gsp_run_until(&c, sym(name.c_str()), kGspBack)) return 2;
                        if (cpp && !gsp_native_find(sym(name.c_str()))->calls) return 2;
                        const auto end = (eq::sys::STCKST - machine::kRamBase) / 8;
                        std::fill(m.ram.begin() + end - 128, m.ram.begin() + (c.r[SP] - machine::kRamBase) / 8, 0);
                        if (!cpp) {
                            expected_ram = m.ram;
                            expected_errors = errors;
                            std::copy_n(c.r, 32, expected_regs.begin());
                            expected_flags = gsp_get_st(&c);
                        } else if (!std::equal(expected_regs.begin(), expected_regs.end(), c.r) ||
                                   expected_ram != m.ram || expected_errors != errors || expected_flags != gsp_get_st(&c)) {
                            std::fprintf(stderr, "%s length=%u current=%u ticks=%u RAM=%d errors=%d flags=%x/%x\n",
                                name.c_str(), length, current, ticks, expected_ram==m.ram, errors==expected_errors,
                                gsp_get_st(&c),expected_flags);
                            return 1;
                        }
                    }
                    ++cases;
                }
    std::printf("%u sleep, dispatch and exit paths match saved registers, process links, stack and diagnostics\n", cases);
    return 0;
}

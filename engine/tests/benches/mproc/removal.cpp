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
std::vector<std::array<uint32_t, 3>> errors;
int record_error(gsp_t *c)
{
    errors.push_back({c->r[A1], c->r[A2], c->r[SP]});
    return 0;
}
}

int check_removal()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::mproc;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    const auto sym = [&](const char *s) { return m.symbol(s); };
    const auto active = sym("ACTIVE"), normal = sym("PRCSTR"), special = sym("SPRCSTR");
    const std::array<uint32_t, 5> slots = {normal, special, normal + P::PRCSIZ, special + P::SPRCSIZ, normal + 2 * P::PRCSIZ};
    const std::array<uint32_t, 5> ids = {0x123, 0x123, 0x8123, 0x122, 0x8123};
    const std::array<uint32_t, 4> classes = {0x123, 0x8123, 0xffff8123, 0x10123};
    auto &c = m.cpu;
    const auto initial = c;
    unsigned cases = 0;
    for (const std::string name : {"KILL", "KIL1C", "KILALL", "KILALLN", "IKIL1C", "IKILALLN"}) {
        const bool one = name == "KILL";
        for (unsigned which = 0; which < (one ? slots.size() + 1 : classes.size()); ++which)
            for (unsigned length : {0u, 1u, 5u})
                for (auto self : {active, normal, special, slots.back()})
                    for (auto mask : {0u, 1u, 0xffff8000u, ~0u}) {
                        std::vector<uint8_t> ram;
                        std::array<uint32_t, 32> regs;
                        decltype(errors) log;
                        uint32_t st = 0;
                        for (bool cpp : {false, true}) {
                            c = initial;
                            gsp_native_clear();
                            if ((cpp && !register_process_lifecycle(sym, error)) ||
                                !gsp_native_register(sym("ERRORLOG"), 1, record_error, "record KILL error")) return 2;
                            std::fill(m.ram.begin(), m.ram.end(), 0x3a);
                            if (cpp && !m.bind_process_pool(error)) return 2;
                            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xf1238000u + 29 * i;
                            c.r[SP] = eq::sys::STCKST;
                            c.r[A13] = self;
                            c.r[A1] = mask;
                            c.r[A0] = one ? (which == slots.size() ? normal + 8 * P::PRCSIZ : slots[which]) : classes[which];
                            gsp_set_st(&c, mask ? 0xf0000030u : 0x30u);
                            wr_long(&c, active, length ? normal : 0);
                            wr_long(&c, sym("FREE"), normal + 6 * P::PRCSIZ);
                            wr_long(&c, sym("SFREE"), special + 3 * P::SPRCSIZ);
                            for (unsigned i = 0; i < length; ++i) {
                                wr_long(&c, slots[i], i + 1 < length ? slots[i + 1] : 0);
                                wr_word(&c, slots[i] + P::PROCID, ids[i]);
                            }
                            errors.clear();
                            if (!gsp_call(&c, sym(name.c_str()))) return 2;
                            if (cpp && !gsp_native_find(sym(name.c_str()))->calls) return 2;
                            const auto end = (eq::sys::STCKST - machine::kRamBase) / 8;
                            std::fill(m.ram.begin() + end - 128, m.ram.begin() + end, 0);
                            if (!cpp) {
                                ram = m.ram;
                                std::copy_n(c.r, 32, regs.begin());
                                st = gsp_get_st(&c);
                                log = errors;
                            } else if (!machine_comparison::same_ram(ram, m) || !std::equal(regs.begin(), regs.end(), c.r) ||
                                       st != gsp_get_st(&c) || log != errors) {
                                std::fprintf(stderr, "%s target=%u length=%u self=%x mask=%x RAM=%d flags=%x/%x errors=%d\n",
                                             name.c_str(), which, length, self, mask, machine_comparison::same_ram(ram, m), st, gsp_get_st(&c), log == errors);
                                return 1;
                            }
                        }
                        ++cases;
                    }
    }
    std::printf("%u targeted and class removals match list order, protected IDs, diagnostics and registers\n", cases);
    return 0;
}

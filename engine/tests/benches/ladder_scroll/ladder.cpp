#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace wwf::game;
struct Result {
    std::vector<uint8_t> ram;
    std::array<uint32_t, 6> process;
    uint32_t wake, delay, random;
    std::vector<int> sound;
    bool operator==(const Result &b) const {
        return ram == b.ram && process == b.process && wake == b.wake &&
               delay == b.delay && random == b.random && sound == b.sound;
    }
};

bool tick(machine::Machine &m, const char *entry, uint32_t ticks, bool button, unsigned opponents, Result &out)
{
    if (!m.load_state("ladder.state")) return false;
    auto &c = m.cpu;
    c.st_rest &= ~GSP_ST_IE;
    auto sym = [&](const char *n) { return m.symbol(n); };
    auto proc = sym("PRCSTR");
    const auto end = sym("SPRCSTR"), idle = sym("PROGRESS::STILL_PROGRESS.wake");
    while (proc < end && rd_long(&c, proc + eq::mproc::PWAKE) != idle) proc += eq::mproc::PRCSIZ;
    if (proc >= end) return false;
    c.r[A13] = proc;
    c.r[A12] = rd_long(&c, proc + eq::mproc::PSPTR);
    const auto sp = c.r[SP];
    c.r[A8] = ticks;
    c.r[A9] = 4 << 16;
    const auto ptrs = sym("process_ptrs"), first = rd_long(&c, ptrs + 32);
    if (!first) return false;
    for (unsigned slot = 2; slot <= 3; ++slot) wr_long(&c, ptrs + 32 * slot, slot <= opponents ? first : 0);
    const auto buttons = sym("switches_cur");
    wr_long(&c, buttons, 0);
    wr_long(&c, buttons + 32, 0);
    gsp_wr(&c, buttons + rd_word(&c, sym("but_offs")), 3, button);
    m.user = &out.sound;
    m.sound_byte = [](void *p, int b) { static_cast<std::vector<int> *>(p)->push_back(b); };
    if (!gsp_run_until(&c, sym(entry), sym("PRCSLP"))) return false;
    out.wake = gsp_pop(&c);
    if (c.r[SP] != sp || c.r[A13] != proc) return false;
    out.delay = c.r[A0];
    out.random = m.hcount_seed;
    std::copy_n(c.r + A8, out.process.size(), out.process.begin());
    out.ram = m.ram;
    const auto offset = [](uint32_t addr) { return (addr - machine::kRamBase) / 8; };
    std::fill(out.ram.begin() + offset(proc + eq::mproc::PSDATA), out.ram.begin() + offset(c.r[A12]), 0);
    std::fill(out.ram.begin() + offset(sp) - 1024, out.ram.begin() + offset(sp), 0);
    return true;
}
} // namespace
int check_ladder()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    gsp_native_clear();
    if (!native::register_all(sym, error)) return 2;
    const int registered = wwf::game::native_count();
    unsigned cases = 0;
    for (auto entry : {"MOVE_PROGRESS", "PROGRESS::MOVE_PROGRESS.wake", "PROGRESS::STILL_PROGRESS.wake"}) {
        for (uint32_t ticks : {0u, 1u, 16u, 17u, 79u, 80u, 81u, 90u}) {
            for (bool button : {false, true}) {
                for (unsigned opponents : {1u, 2u, 3u}) {
                    Result orig{}, actual{};
                    wwf::game::set_native_count(0);
                    const bool ok = tick(m, entry, ticks, button, opponents, orig);
                    wwf::game::set_native_count(registered);
                    if (!ok || !tick(m, entry, ticks, button, opponents, actual) || !(orig == actual)) {
                        std::fprintf(stderr, "ladder tick mismatch: %s ticks=%u button=%d opponents=%u wake=%08x/%08x\n",
                                     entry, ticks, button, opponents, orig.wake, actual.wake);
                        return 1;
                    }
                    ++cases;
                }
            }
        }
    }
    std::printf("%u ladder process cases matched through the next sleep\n", cases);
    return 0;
}

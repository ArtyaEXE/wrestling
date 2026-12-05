#include "machine/machine.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace wwf::game;
struct Tick {
    std::array<uint32_t, 6> locals;
    uint32_t wake, random;
    std::vector<uint8_t> ram;
    std::vector<int> sound;
    bool operator==(const Tick &b) const {
        return locals == b.locals && wake == b.wake && random == b.random && ram == b.ram && sound == b.sound;
    }
};
bool run(machine::Machine &m, bool reset, unsigned ticks, int speed, std::vector<Tick> &history)
{
    if (!m.load_state("ladder.state")) return false;
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    c.st_rest &= ~GSP_ST_IE;
    c.r[A13] = rd_long(&c, sym("process_ptrs"));
    c.r[A12] = rd_long(&c, c.r[A13] + eq::mproc::PSPTR);
    const auto sp = c.r[SP];
    wr_word(&c, sym("WHAT_DELAY"), ticks);
    wr_word(&c, sym("WHAT_SPEED"), speed);
    wr_long(&c, c.r[A12], kGspBack);
    std::vector<int> sounds;
    m.user = &sounds;
    m.sound_byte = [](void *p, int b) { static_cast<std::vector<int> *>(p)->push_back(b); };
    const auto sleeper = sym("PRCSLP"), finish = sym("PROGRESS::OPEN_NEXT_BLOC.wake2");
    auto next = sym(reset ? "RESETUP_PROGRESS" : "OPEN_PROGRESS_SCREEN");
    if (reset) gsp_push(&c, kGspBack);
    for (unsigned i = 0; i <= ticks + 1; ++i) {
        const bool returning = reset || next == finish;
        if (!gsp_run_until(&c, next, returning ? kGspBack : sleeper)) return false;
        next = returning ? kGspBack : gsp_pop(&c);
        if (c.r[SP] != sp || (!returning && c.r[A0] != 1)) return false;
        Tick t{{}, next, m.hcount_seed, m.ram, sounds};
        std::copy_n(c.r + A8, t.locals.size(), t.locals.begin());
        const auto end = (sp - machine::kRamBase) / 8;
        std::fill(t.ram.begin() + end - 1024, t.ram.begin() + end, 0);
        history.push_back(std::move(t));
        if (returning) return reset || i == ticks + 1;
    }
    return false;
}
} // namespace

int check_door()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    gsp_native_clear();
    if (!native::register_all([&](const char *n) { return m.symbol(n); }, error)) return 2;
    const int registered = wwf::game::native_count();
    unsigned cases = 0;
    for (bool reset : {true, false}) for (unsigned ticks : {1u, 2u, 10u, 20u}) {
        for (int speed : {-20, 0, 10, 20}) {
            std::vector<Tick> orig, cpp;
            wwf::game::set_native_count(0);
            const bool ok = run(m, reset, ticks, speed, orig);
            wwf::game::set_native_count(registered);
            if (!ok || !run(m, reset, ticks, speed, cpp) || orig != cpp) {
                std::fprintf(stderr, "opening mismatch: reset=%d ticks=%u speed=%d\n", reset, ticks, speed);
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u opening and renderer cases matched at every sleep and return\n", cases);
    return 0;
}

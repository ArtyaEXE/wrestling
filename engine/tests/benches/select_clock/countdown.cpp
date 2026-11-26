#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_select_clock(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;

enum class Stop { none, sleep, die };
Stop stopped;
std::vector<uint32_t> sound;
int at_sleep(gsp_t *c) { stopped = Stop::sleep; c->pc = kGspBack; return 1; }
int at_die(gsp_t *c) { stopped = Stop::die; c->pc = kGspBack; return 1; }
int at_sound(gsp_t *c)
{
    sound.insert(sound.end(), {c->r[A0], c->r[A14], c->r[SP]});
    return returns(c);
}

struct Result {
    std::vector<std::array<uint32_t, 38>> ticks;
    std::vector<uint32_t> sounds;
    std::vector<uint8_t> ram;
    std::vector<uint16_t> palette;
};

bool run(machine::Machine &m, bool digits, bool cpp, Result &out)
{
    if (!m.load_state("ladder.state")) return false;
    gsp_native_clear();
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    const auto process = sym("PRCSTR"), old_status = sym("OLD_PSTATUS"), status = sym("PSTATUS");
    const auto expired = sym("time_out"), base_sp = c.r[SP];
    const auto start = sym(digits ? "clock_digits" : "select_clock");
    const auto wake = sym(digits ? "SELECT::__blk355.loop.wake" : "SELECT::__blk355.waitloop.wake");
    std::string error;
    if (cpp && !register_select_clock(sym, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return false;
    }
    if (!gsp_native_register(sym("PRCSLP"), 1, at_sleep, "bench sleep") ||
        !gsp_native_register(sym("SUCIDE"), 1, at_die, "bench die") ||
        !gsp_native_register(sym("triple_sound"), 1, at_sound, "bench sound")) return false;
    sound.clear();
    c.st_rest &= ~GSP_ST_IE;
    c.r[A10] = process;
    wr_word(&c, old_status, 0);
    wr_word(&c, expired, 0);
    wr_word(&c, status, 1);
    // Buy in just before the clock runs out, then hold OLD_PSTATUS through another expiry.
    constexpr unsigned period = 15 * eq::display::TSEC;
    constexpr unsigned buyin = period - 1;
    const unsigned timer_end = buyin + 2 * period;
    // Upper word noise distinguishes the word-sized process read from a long read.
    const unsigned remaining[] = {0, 384, 383, 320, 319, 255, 255, 191, 127, 63, 0xffff, 0};
    const unsigned last = digits ? unsigned(std::size(remaining)) : timer_end;
    auto entry = start;
    for (unsigned i = 0; i <= last; ++i) {
        if (digits) {
            if (i != last) wr_long(&c, process + eq::mproc::PA9, 0x57810000 | remaining[i]);
            wr_word(&c, old_status, i == 5);
            wr_word(&c, expired, i == last);
        } else {
            if (i == buyin) wr_word(&c, status, 3);
            wr_word(&c, old_status, i == buyin + period);
        }
        stopped = Stop::none;
        if (!gsp_run_until(&c, entry, kGspBack) || stopped == Stop::none) return false;
        const auto continuation = stopped == Stop::sleep ? gsp_pop(&c) : 0u;
        std::array<uint32_t, 38> tick{};
        std::copy_n(c.r, 32, tick.begin());
        tick[32] = continuation;
        tick[33] = gsp_get_st(&c);
        tick[34] = rd_word(&c, expired);
        if (digits) {
            tick[35] = rd_long(&c, c.r[A8] + eq::display::OIMG);
            tick[36] = rd_long(&c, c.r[A8] + eq::display::OYVAL);
        }
        tick[37] = unsigned(sound.size());
        out.ticks.push_back(tick);
        if (stopped == Stop::die || continuation != wake) break;
        entry = continuation;
    }
    if (cpp && (!gsp_native_find(start)->calls || !gsp_native_find(wake)->calls)) return false;
    out.ram = m.ram;
    out.palette = m.colram;
    out.sounds = sound;
    // Calls leave unused return addresses below the restored system stack.
    auto top = out.ram.begin() + (base_sp - machine::kRamBase) / 8;
    std::fill(top - 256, top, 0);
    if (!cpp && (out.ticks.size() != last + 1 || stopped != Stop::die || (digits && sound.empty()))) {
        std::fprintf(stderr, "original clock did not complete the scenario\n");
        return false;
    }
    return true;
}
} // namespace

int check_countdown()
{
    wwf::machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    for (bool digits : {false, true}) {
        Result original, actual;
        if (!run(m, digits, false, original) || !run(m, digits, true, actual)) return 2;
        if (original.ticks != actual.ticks || original.sounds != actual.sounds ||
            original.ram != actual.ram || original.palette != actual.palette) {
            std::fprintf(stderr, "%s: %zu/%zu ticks, %zu/%zu sound calls\n", digits ? "digits" : "timer",
                         original.ticks.size(), actual.ticks.size(), original.sounds.size()/3, actual.sounds.size()/3);
            for (size_t i = 0; i < std::min(original.ticks.size(), actual.ticks.size()); ++i) {
                if (original.ticks[i] == actual.ticks[i]) continue;
                for (size_t j = 0; j < original.ticks[i].size(); ++j)
                    if (original.ticks[i][j] != actual.ticks[i][j])
                        std::fprintf(stderr, "tick %zu field %zu: %08x/%08x\n", i, j, original.ticks[i][j], actual.ticks[i][j]);
                break;
            }
            return 1;
        }
    }
    return 0;
}

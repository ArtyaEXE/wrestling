#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game
{
bool register_text_render(const SymbolLookup &, std::string &);
bool register_initials_entry(const SymbolLookup &, std::string &);
bool register_images(const SymbolLookup &, std::string &);
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
} // namespace wwf::game

namespace
{
using namespace wwf;
using namespace wwf::game;
namespace P = eq::mproc;

struct Case {
    int ticks, cursor, used, length, debounce, hold;
    unsigned button, down, held;
    const char *letters;
    bool finish_now = false;
    const char *entry = nullptr;
};

struct Result {
    std::vector<uint8_t> ram, cmos;
    std::vector<uint16_t> palette;
    std::vector<int> sound;
    std::vector<uint32_t> delays;
    uint32_t wake, stack, random, cursor, hold, debounce;
    bool operator==(const Result &b) const
    {
        return ram == b.ram && cmos == b.cmos && palette == b.palette && sound == b.sound && delays == b.delays &&
               wake == b.wake && stack == b.stack && random == b.random && cursor == b.cursor && hold == b.hold &&
               debounce == b.debounce;
    }
};

uint32_t find_editor(machine::Machine &m, uint32_t wake)
{
    for (auto p = m.symbol("PRCSTR"); p < m.symbol("SPRCSTR"); p += P::PRCSIZ)
        if (rd_long(&m.cpu, p + P::PWAKE) == wake) return p;
    return 0;
}

bool compare_run(machine::Machine &m, const char *fixture, const Case &test, unsigned side, bool cpp, Result &out)
{
    if (!m.load_state(fixture)) return false;
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    auto &r = c.r;
    gsp_native_clear();
    std::string error;
    if (cpp && (!register_images(sym, error) || !register_wrestle_leaves(sym, error) ||
                !register_text_render(sym, error) || !register_initials_entry(sym, error))) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return false;
    }

    const auto wake = sym("HSTD::no_need_for_timer.wake");
    const auto process = find_editor(m, wake);
    if (!process) {
        std::fprintf(stderr, "no sleeping editor in the original fixture\n");
        return false;
    }
    r[A13] = process;
    r[A12] = rd_long(&c, process + P::PSPTR);
    r[A8] = rd_long(&c, process + P::PA8);
    r[A9] = test.cursor;
    r[A10] = test.hold;
    r[A11] = test.debounce;
    c.st_rest &= ~GSP_ST_IE;
    const uint32_t base_sp = r[SP];
    const uint32_t first = sym("entered_inits") + side * 48;
    wr_word(&c, process + P::PDATA + 64, side);
    for (unsigned i = 0; i < 6; ++i)
        gsp_wr(&c, first + 8 * i, 8, i < std::char_traits<char>::length(test.letters) ? test.letters[i] : 0);
    wr_long(&c, r[A12], first + test.length * 8);
    wr_long(&c, r[A12] + 32, first + test.used * 8);
    wr_long(&c, r[A12] + 64, first);
    wr_long(&c, r[A12] + 96, 0);
    wr_long(&c, r[A12] + 128, test.ticks);
    wr_long(&c, r[A12] + 160, kGspBack); // parent process return
    const uint32_t switches = sym("switches_down"), current = sym("switches_cur");
    wr_long(&c, switches, 0);
    wr_long(&c, current, 0);
    gsp_wr(&c, switches + rd_word(&c, sym("but_offs") + 16 * side), 3, test.button);
    gsp_wr(&c, switches + rd_word(&c, sym("joy_offs") + 16 * side), 4, test.down);
    gsp_wr(&c, current + rd_word(&c, sym("joy_offs") + 16 * side), 4, test.held);
    m.user = &out.sound;
    m.sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };

    const auto sleeper = sym("PRCSLP"), final_wake = sym("HSTD::select_set.wake");
    uint32_t start = test.entry ? sym(test.entry) : wake;
    if (test.entry) {
        r[A12] += 160; // begin at the parent frame, before the editor has saved anything
        wr_long(&c, r[A12], kGspBack);
    }
    // A second tick exercises reuse of a live digit object and its image change at a boundary.
    for (int step = 0; step < 2; ++step) {
        const bool returning = start == final_wake || (test.finish_now && step == 0);
        if (!gsp_run_until(&c, start, returning ? kGspBack : sleeper)) {
            std::fprintf(stderr, "fault at %08x: %s\n", c.fault_pc, c.fault ? c.fault : "unknown");
            return false;
        }
        out.wake = returning ? kGspBack : gsp_pop(&c);
        if (out.wake == kGspBack) break;
        out.delays.push_back(r[A0]);
        if (out.wake != wake && out.wake != final_wake) return false;
        start = out.wake;
        wr_long(&c, switches, 0);
    }
    if (cpp && !gsp_native_find(test.entry ? sym(test.entry) : wake)->calls) return false;
    out.stack = r[A12];
    out.cursor = r[A9];
    out.hold = r[A10];
    out.debounce = r[A11];
    out.random = m.hcount_seed;
    out.ram = m.ram;
    out.palette = m.colram;
    out.cmos = m.cmos;
    // Spent call slots and the inactive part of this process's stack are scratch. Keep live
    // process stack slots in the comparison, including the ticks, digit and string pointers.
    auto clear = [&](uint32_t lo, uint32_t hi) {
        std::fill(out.ram.begin() + (lo - machine::kRamBase) / 8, out.ram.begin() + (hi - machine::kRamBase) / 8,
                  0);
    };
    clear(process + P::PSDATA, out.stack);
    clear(base_sp - 8192, base_sp);
    return true;
}
} // namespace

int main(int argc, char **argv)
{
    machine::Machine m;
    std::string error;
    if (argc != 2 || !m.init("../../xlat", error)) {
        std::fprintf(stderr, "initials fixture: %s\n", error.c_str());
        return 2;
    }
    const Case cases[] = {{0, 0, 0, 5, 0, 0, 0, 0, 0, "", false, "enter_initials_beaten"},
                          {0, 0, 0, 3, 0, 0, 0, 0, 0, "", false, "enter_initials_streak"},
                          {0, 0, 0, 3, 0, 0, 0, 0, 0, "", false, "enter_initials_top_20"},
                          {752, 0, 0, 3, 2, 3, 0, 0, 0, "A"},
                          {751, 0, 0, 3, 2, 3, 0, 0, 0, "A"},
                          {750, 0, 0, 3, 2, 3, 0, 0, 0, "A"},
                          {150, 0, 0, 5, 2, 3, 0, 0, 0, "A"},
                          {149, 0, 0, 5, 2, 3, 0, 0, 0, "A"},
                          {2, 0, 0, 3, 2, 3, 0, 0, 0, "A"},
                          {1, 0, 0, 3, 2, 3, 0, 0, 0, "A"},
                          {900, 0, 2, 3, 2, 3, 1, 0, 0, "ATA"},
                          {900, 0, 3, 3, 2, 3, 1, 0, 0, "ABC"},
                          {900, 28, 1, 3, 2, 3, 1, 0, 0, "AB"},
                          {900, 28, 0, 3, 2, 3, 1, 0, 0, ""},
                          {900, 29, 2, 3, 2, 3, 1, 0, 0, "AB"},
                          {900, 29, 0, 5, 2, 3, 1, 0, 0, ""},
                          {900, 29, 3, 5, 2, 3, 1, 0, 0, "SEGA", true},
                          {900, 29, 3, 3, 2, 3, 1, 0, 0, "MJT"},
                          {900, 29, 3, 3, 2, 3, 1, 0, 0, "JMS"},
                          {900, 0, 0, 3, 0, 1, 0, 1, 0, "A"},
                          {900, 29, 0, 3, 0, 1, 0, 8, 0, "A"},
                          {900, 27, 0, 3, 0, 1, 0, 0, 8, "A"},
                          {900, 28, 0, 3, 0, 1, 0, 8, 0, "A"},
                          {900, 0, 3, 3, 0, 1, 0, 0, 2, "ABC"},
                          {900, 0, 0, 3, 0, 1, 0, 0, 0, "A"}};
    unsigned count = 0;
    for (unsigned side : {0u, 1u})
        for (const auto &test : cases) {
            Result want{}, actual{};
            if (!compare_run(m, argv[1], test, side, false, want) ||
                !compare_run(m, argv[1], test, side, true, actual) || !(actual == want)) {
                std::fprintf(stderr, "case %u player %u ticks %d cursor %d: wake %x/%x SP %x/%x HCOUNT %x/%x\n",
                             count, side, test.ticks, test.cursor, want.wake, actual.wake, want.stack,
                             actual.stack, want.random, actual.random);
                if (want.ram.size() == actual.ram.size() && !want.ram.empty()) {
                    auto diff = std::mismatch(want.ram.begin(), want.ram.end(), actual.ram.begin());
                    if (diff.first != want.ram.end())
                        std::fprintf(stderr, "first RAM difference at %08x: %02x/%02x\n",
                                     unsigned(machine::kRamBase + (diff.first - want.ram.begin()) * 8),
                                     *diff.first, *diff.second);
                }
                return 1;
            }
            ++count;
        }
    std::printf("%u original/native initials cases matched\n", count);
    return 0;
}

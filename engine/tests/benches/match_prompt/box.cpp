#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
bool register_match_choice(const SymbolLookup &, std::string &);
bool register_match_prompt(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;

struct Run {
    machine::Machine m;
    uint32_t next, sleeper, cleanup, sp, proc;
    std::vector<int> sounds;
    bool reset(int type, uint32_t y)
    {
        if (!m.load_state("ladder.state")) return false;
        game_ram_bytes = m.ram.data();
        auto &c = m.cpu;
        c.st_rest &= ~GSP_ST_IE;
        proc = m.symbol("PRCSTR");
        while (proc < m.symbol("SPRCSTR") &&
               rd_long(&c, proc + eq::mproc::PWAKE) != m.symbol("PROGRESS::STILL_PROGRESS.wake"))
            proc += eq::mproc::PRCSIZ;
        if (proc >= m.symbol("SPRCSTR")) return false;
        c.r[A13] = proc;
        c.r[A12] = rd_long(&c, proc + eq::mproc::PSPTR) - 32;
        wr_long(&c, c.r[A12], kGspBack);
        c.r[A2] = 0xa2a2;
        c.r[A3] = 0xa3a3;
        sp = c.r[SP];
        next = m.symbol("ask_belt_question");
        sleeper = m.symbol("PRCSLP");
        cleanup = m.symbol("PROGRESS::__blk423.rr_aud_bypass.wake");
        wr_word(&c, m.symbol("question_type"), type);
        wr_long(&c, m.symbol("WORLDTLY"), y);
        sounds.clear();
        m.user = &sounds;
        m.sound_byte = [](void *s, int b) { static_cast<std::vector<int> *>(s)->push_back(b); };
        return true;
    }
    bool tick(bool cpp, unsigned frame, unsigned players, unsigned lower)
    {
        game_ram_bytes = m.ram.data();
        auto &c = m.cpu;
        const auto switches = m.symbol("switches_cur");
        wr_long(&c, switches, 0);
        wr_long(&c, switches + 32, 0);
        for (unsigned player = 0; player < 2; ++player) {
            const auto joy = rd_word(&c, m.symbol("joy_offs") + player * 16);
            const auto buttons = rd_word(&c, m.symbol("but_offs") + player * 16);
            if (frame < 16 && (lower & (1u << player))) gsp_wr(&c, switches + joy, 4, 2);
            if (!players && frame == 15) gsp_wr(&c, switches + joy, 4, 1);
            if (frame >= 16 + player && (players & (1u << player))) gsp_wr(&c, switches + buttons, 3, 1);
        }
        gsp_native_clear();
        if (cpp) {
            std::string error;
            auto sym = [&](const char *s) { return m.symbol(s); };
            if (!register_wrestle_leaves(sym, error) || !register_match_choice(sym, error) || !register_match_prompt(sym, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                return false;
            }
        }
        const bool returning = next == cleanup;
        if (!gsp_run_until(&c, next, returning ? kGspBack : sleeper)) {
            std::fprintf(stderr, "prompt failed at %08x (entry %08x)\n", c.pc, next);
            return false;
        }
        next = returning ? kGspBack : gsp_pop(&c);
        return c.r[SP] == sp;
    }
};

bool compare(const Run &a, const Run &b)
{
    const auto &c = a.m.cpu, &d = b.m.cpu;
    if (a.next != b.next || !std::equal(c.r + A8, c.r + A14, d.r + A8) ||
        a.m.hcount_seed != b.m.hcount_seed || a.sounds != b.sounds || a.m.cmos != b.m.cmos ||
        (a.next != kGspBack && c.r[A0] != d.r[A0])) {
        std::fprintf(stderr, "next %08x/%08x delay %u/%u\n", a.next, b.next, c.r[A0], d.r[A0]);
        for (int i = A8; i <= A13; ++i)
            if (c.r[i] != d.r[i]) std::fprintf(stderr, "A%d %08x/%08x\n", i, c.r[i], d.r[i]);
        return false;
    }
    const auto same = [&](uint32_t lo, uint32_t hi) {
        size_t first = (lo - machine::kRamBase) / 8, last = (hi - machine::kRamBase) / 8;
        auto diff = std::mismatch(a.m.ram.begin() + first, a.m.ram.begin() + last, b.m.ram.begin() + first);
        if (diff.first == a.m.ram.begin() + last) return true;
        std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8 * (diff.first - a.m.ram.begin())),
                     *diff.first, *diff.second);
        return false;
    };
    // Ignore discarded call frames, retaining saved process registers and every live A12 slot.
    return same(machine::kRamBase, a.proc + eq::mproc::PSDATA) &&
           same(c.r[A12], a.sp - 8192) && same(a.sp, machine::kRamEnd);
}
} // namespace

int check_box()
{
    Run orig{}, cpp{};
    std::string error;
    if (!orig.m.init("../../xlat", error) || !cpp.m.init("../../xlat", error)) return 2;
    unsigned cases = 0;
    for (unsigned type : {0u, 1u})
        for (unsigned players : {0u, 1u, 2u, 3u})
            for (unsigned lower : {0u, 1u, 2u, 3u})
                for (uint32_t y : {0u, (228u << 16) - 1, 228u << 16}) {
                    // Cursor-flash children run on the scheduler in the game. For the isolated
                    // two-player parent, confirm before it needs the scheduler to recycle them.
                    if (type && (players == 0 || (players != 3 && (players & lower)))) continue;
                    if (!orig.reset(type, y) || !cpp.reset(type, y)) return 2;
                    unsigned blinks = 0;
                    for (unsigned frame = 0; frame < 400; ++frame) {
                        if (!orig.tick(false, frame, players, lower) || !cpp.tick(true, frame, players, lower) ||
                            !compare(orig, cpp)) {
                            std::fprintf(stderr, "prompt type=%u players=%u lower=%u y=%08x tick=%u\n",
                                         type, players, lower, y, frame);
                            return 1;
                        }
                        if (orig.next == kGspBack) break;
                        const auto delay = orig.m.cpu.r[A0];
                        if ((frame == 0 && delay != 2) || (orig.next == orig.cleanup && delay != 15)) return 1;
                        if (delay == 3) ++blinks;
                    }
                    if (cpp.next != kGspBack || blinks != 6 || cpp.m.cpu.r[A2] != 0xa2a2 ||
                        cpp.m.cpu.r[A3] != 0xa3a3) return 1;
                    ++cases;
                }
    std::printf("%u complete prompts match at every sleep and return, including audit CMOS and sounds\n", cases);
    return 0;
}

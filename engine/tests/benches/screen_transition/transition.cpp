#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_screen_transition(const SymbolLookup &, std::string &);
}

int check_transition()
{
    using namespace wwf;
    using namespace game;
    struct Run {
        machine::Machine m;
        uint32_t next, proc, system_stack;
        std::vector<int> sounds;
    } orig{}, cpp{};
    std::string error;
    if (!orig.m.init("../../xlat", error) || !cpp.m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return orig.m.symbol(s); };
    const auto finish = sym("SCREEN::EXIT_CLOSE_LINE.wake"), sleeper = sym("PRCSLP");
    unsigned cases = 0;
    for (bool opening : {false, true})
        for (bool attract : {false, true})
            for (bool held : {false, true})
                for (int delay : {-3, -1, 0, 1, 3})
                    for (unsigned speed : {2u, 8u, 17u}) {
                        for (auto *run : {&orig, &cpp}) {
                            auto &m = run->m;
                            if (!m.load_state("ladder.state")) return 2;
                            game_ram_bytes = m.ram.data();
                            auto &c = m.cpu;
                            c.st_rest &= ~GSP_ST_IE;
                            run->proc = sym("PRCSTR");
                            c.r[A13] = run->proc;
                            c.r[A12] = run->proc + eq::mproc::PRCSIZ - 32;
                            wr_long(&c, c.r[A12], kGspBack);
                            run->system_stack = c.r[SP];
                            c.r[A8] = speed;
                            c.r[A9] = delay;
                            wr_word(&c, sym("WHAT_SPEED"), speed);
                            wr_word(&c, sym("GAMSTATE"), attract ? eq::game::INAMODE : eq::game::INSELECT);
                            const auto buttons = sym("switches_cur");
                            wr_long(&c, buttons, 0);
                            wr_long(&c, buttons + 32, 0);
                            gsp_wr(&c, buttons + rd_word(&c, sym("but_offs")), 3, held);
                            m.user = &run->sounds;
                            m.sound_byte = [](void *p, int sound){ static_cast<std::vector<int> *>(p)->push_back(sound); };
                            run->sounds.clear();
                            run->next = sym(opening ? "OPEN_SCREEN_LINE" : "CLOSE_SCREEN_LINE");
                        }
                        unsigned steps = 0;
                        for (; orig.next != kGspBack && steps < 9; ++steps) {
                            for (auto *run : {&orig, &cpp}) {
                                auto &c = run->m.cpu;
                                game_ram_bytes = run->m.ram.data();
                                gsp_native_clear();
                                if (run == &cpp && !register_screen_transition(sym, error)) return 2;
                                const bool returning = run->next == finish;
                                if (!gsp_run_until(&c, run->next, returning ? kGspBack : sleeper)) return 2;
                                run->next = returning ? kGspBack : gsp_pop(&c);
                            }
                            const auto &a = orig.m.cpu, &b = cpp.m.cpu;
                            const auto sp = (orig.system_stack - machine::kRamBase) / 8;
                            const bool ram = std::equal(orig.m.ram.begin(), orig.m.ram.begin()+sp-512, cpp.m.ram.begin()) &&
                                std::equal(orig.m.ram.begin()+sp, orig.m.ram.end(), cpp.m.ram.begin()+sp);
                            if (!ram || orig.next != cpp.next || orig.sounds != cpp.sounds || orig.m.hcount_seed != cpp.m.hcount_seed ||
                                !(std::equal(a.r+A8, a.r+A14, b.r+A8) && a.r[SP] == b.r[SP] && b.r[SP] == orig.system_stack) ||
                                (orig.next != kGspBack && a.r[A0] != b.r[A0])) {
                                std::fprintf(stderr, "line transition open=%d attract=%d held=%d delay=%d speed=%u step=%u next=%x/%x\n",
                                             opening, attract, held, delay, speed, steps, orig.next, cpp.next);
                                if (!ram) {
                                    auto diff = std::mismatch(orig.m.ram.begin(), orig.m.ram.begin()+sp-512, cpp.m.ram.begin());
                                    if (diff.first != orig.m.ram.begin()+sp-512)
                                        std::fprintf(stderr,"RAM %08x %02x/%02x\n", unsigned(machine::kRamBase+8*(diff.first-orig.m.ram.begin())), *diff.first,*diff.second);
                                }
                                return 1;
                            }
                        }
                        if (orig.next != kGspBack || steps != (delay ? 8u : 2u)) return 1;
                        ++cases;
                    }
    std::printf("%u complete line transitions match every child creation, sleep and process return\n", cases);
    return 0;
}

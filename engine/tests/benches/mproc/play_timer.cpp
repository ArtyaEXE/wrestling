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

int check_play_timer()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    const auto sym = [&](const char *s) { return m.symbol(s); };
    const auto slot = sym("PRCSTR"), active = sym("ACTIVE"), input_word = slot + 8 * eq::mproc::PRCSIZ;
    auto &c = m.cpu;
    const auto initial = c;
    unsigned count = 0;
    for (const auto state : {eq::game::INAMODE, eq::game::INGAME})
        for (const auto buttons : {0u, 0x7171u, 0x7170u, 0x0202u, 0x8282u})
            for (const auto window : {0u, 1u, 2u, 0xffffu})
                for (const auto countdown : {0u, 1u, 2u, 0x8000u})
                    for (const auto elapsed : {0u, 1u, 0xffffu})
                        for (bool empty : {false, true}) {
                            std::array<uint32_t, 32> regs;
                            std::vector<uint8_t> ram;
                            decltype(errors) log;
                            uint32_t flags = 0;
                            for (bool cpp : {false, true}) {
                                c = initial;
                                gsp_native_clear();
                                if ((cpp && !register_process_lifecycle(sym, error)) ||
                                    !gsp_native_register(sym("ERRORLOG"), 1, observe_error, "watch timer allocation errors")) return 2;
                                std::fill(m.ram.begin(), m.ram.end(), 0);
                                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xface04u + 33 * i;
                                c.r[SP] = eq::sys::STCKST;
                                c.r[A13] = slot;
                                gsp_set_st(&c, 0x30);
                                const auto next = slot + eq::mproc::PRCSIZ;
                                wr_long(&c, active, slot);
                                wr_long(&c, sym("FREE"), empty ? 0 : next);
                                wr_long(&c, next, next + eq::mproc::PRCSIZ);
                                wr_word(&c, sym("GAMSTATE"), state);
                                wr_long(&c, sym("_switch_addr"), input_word);
                                wr_word(&c, input_word, ~buttons);
                                wr_word(&c, sym("OCT_FLG"), window);
                                wr_word(&c, sym("playtimer"), countdown);
                                wr_word(&c, sym("dirqtimer"), elapsed);
                                errors.clear();
                                if (!gsp_call(&c, sym("L_TIMER"))) return 2;
                                const auto sp = (eq::sys::STCKST - machine::kRamBase) / 8;
                                std::fill(m.ram.begin() + sp - 128, m.ram.begin() + sp, 0);
                                if (!cpp) {
                                    ram = m.ram;
                                    std::copy_n(c.r, 32, regs.begin());
                                    flags = gsp_get_st(&c);
                                    log = errors;
                                } else if (ram != m.ram || !std::equal(regs.begin(), regs.end(), c.r) ||
                                           flags != gsp_get_st(&c) || log != errors) {
                                    std::fprintf(stderr, "L_TIMER state=%u input=%x window=%u timer=%u elapsed=%u empty=%d RAM=%d flags=%x/%x errors=%d\n",
                                                 state, buttons, window, countdown, elapsed, empty, ram == m.ram, flags, gsp_get_st(&c), log == errors);
                                    return 1;
                                }
                            }
                            ++count;
                        }
    std::printf("%u scheduler timer cases match input windows, spawned processes, timer reset and diagnostics\n", count);
    return 0;
}

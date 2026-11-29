#include "../sound_writes.h"
#include "game/mproc.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace {
using namespace wwf;
using namespace game;
namespace M = eq::mproc;
enum class Case { background, delayed, ordinary, rollover, timeout, shadow, winner, caption, busy, p1, p2, neither, over };

struct Result {
    uint32_t wake, delay, bg, ticks, time, over;
    std::array<uint32_t, 7> locals; // A8..A13 and the machine stack pointer
    std::vector<uint8_t> ram, cmos;
    std::vector<uint16_t> palette;
    std::vector<sound_bench::Write> sound;
};

bool run(machine::Machine &m, Case trial, bool port, Result &out)
{
    if (!m.load_state("match_loop.state")) return false;
    auto &c = m.cpu;
    auto sym = [&](const char *name){ return m.symbol(name); };
    const auto wake = sym("WRESTLE::__blk363.no_bg.wake");
    auto process = rd_long(&c, sym("ACTIVE"));
    while (process && rd_long(&c, process + M::PWAKE) != wake) process = rd_long(&c, process);
    if (!process) { std::fprintf(stderr, "match process missing from fight fixture\n"); return false; }
    c.r[A13] = process;
    c.r[A12] = rd_long(&c, process + M::PSPTR);
    for (int i = 0; i < 4; ++i) c.r[A8 + i] = rd_long(&c, process + M::PA8 + 32 * i);
    c.st_rest &= ~GSP_ST_IE;
    const auto sp = c.r[SP];
    auto entry = wake;
    auto target = sym("PRCSLP");
    wr_word(&c, sym("bgnd_cntr"), 3);
    wr_word(&c, sym("match_over"), 0);
    switch (trial) {
    case Case::background: case Case::delayed:
        entry = sym("__blk363#loop");
        wr_word(&c, sym("bgnd_cntr"), 1);
        wr_word(&c, sym("audit_ud_flag"), trial == Case::delayed);
        break;
    case Case::rollover: case Case::timeout:
        if (trial == Case::timeout) {
            // A solo match may leave the second human slot empty. Exercise both timeout writes.
            const auto roster = sym("process_ptrs");
            for (unsigned side = 0; side < 2; ++side) {
                auto wrestler = rd_long(&c, roster + side * 32);
                if (!wrestler) {
                    for (unsigned i = 2; i < eq::game::NUM_WRES && !wrestler; ++i)
                        wrestler = rd_long(&c, roster + i * 32);
                    if (!wrestler) return false;
                    wr_long(&c, roster + side * 32, wrestler);
                }
                wr_long(&c, wrestler + eq::plyr::OBJ_ZVEL, 0x12345 + side);
            }
        }
        wr_long(&c, sym("match_time"), 0);
        wr_word(&c, sym("PSTATUS"), trial == Case::timeout);
        break;
    case Case::shadow: case Case::winner:
        entry = sym("WRESTLE::__blk363.wait.wake");
        c.r[A9] = trial == Case::winner ? 1 : 2;
        break;
    case Case::caption:
        if (const auto object = rd_long(&c, sym("OBJLST")))
            wr_word(&c, object + eq::display::OID, eq::game::TYPTEXT | eq::game::SUBMES1);
        else return false;
        entry = sym("WRESTLE::__blk363.wait1.wake");
        c.r[A9] = 1;
        break;
    case Case::busy: case Case::p1: case Case::p2: case Case::neither: {
        entry = sym("WRESTLE::__blk363.wait2.wake");
        wr_word(&c, sym("p1rounds"), trial == Case::p1 ? 2 : 1);
        wr_word(&c, sym("p2rounds"), trial == Case::p2 ? 2 : 3);
        auto other = rd_long(&c, sym("ACTIVE"));
        while (other) {
            if (other != process && rd_word(&c, other + M::PROCID) == eq::game::ANNC_PID)
                wr_word(&c, other + M::PROCID, 0);
            other = rd_long(&c, other);
        }
        if (trial == Case::busy) {
            other = rd_long(&c, sym("ACTIVE"));
            if (other == process) other = rd_long(&c, other);
            if (!other) return false;
            wr_word(&c, other + M::PROCID, eq::game::ANNC_PID);
        }
        break;
    }
    case Case::over:
        wr_word(&c, sym("match_over"), 2);
        target = kGspBack;
        wr_long(&c, c.r[A12], target);
        break;
    case Case::ordinary:
        wr_long(&c, sym("match_time"), 1u << 16); // Only the tens digit remains.
        break;
    }
    gsp_native_clear();
    std::string error;
    if (port && !native::register_all(sym, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
    sound_bench::Output sound;
    sound.attach(m);
    if (!gsp_run_until(&c, entry, target)) return false;
    if (port) {
        const auto *handler = gsp_native_find(entry);
        if (!handler || !handler->calls) return false;
    }
    out.wake = target == kGspBack ? c.pc : gsp_pop(&c);
    out.delay = c.r[A0];
    out.bg = rd_word(&c, sym("bgnd_cntr"));
    out.ticks = rd_word(&c, sym("round_tickcount"));
    out.time = rd_long(&c, sym("match_time"));
    out.over = rd_word(&c, sym("match_over"));
    std::copy(c.r + A8, c.r + A14, out.locals.begin());
    out.locals.back() = c.r[SP];
    out.ram = m.ram;
    // Spent machine-call slots are scratch. Keep the live process stack and the game data.
    std::fill(out.ram.begin() + (sp - 8192 - machine::kRamBase) / 8,
              out.ram.begin() + (sp - machine::kRamBase) / 8, 0);
    out.cmos = m.cmos;
    out.palette = m.colram;
    out.sound = sound.writes;
    return true;
}
}

int check_round()
{
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    for (Case trial : {Case::background, Case::delayed, Case::ordinary, Case::rollover, Case::timeout, Case::shadow,
                       Case::winner, Case::caption, Case::busy, Case::p1, Case::p2, Case::neither, Case::over}) {
        Result a{}, b{};
        if (!run(m, trial, false, a) || !run(m, trial, true, b)) {
            std::fprintf(stderr, "match loop fixture stopped in case %u at %08x\n", unsigned(trial), m.cpu.pc);
            return 2;
        }
        if (a.wake != b.wake || a.delay != b.delay || a.locals != b.locals || a.bg != b.bg || a.ticks != b.ticks ||
            a.time != b.time || a.over != b.over || a.ram != b.ram || a.cmos != b.cmos || a.palette != b.palette ||
            a.sound != b.sound) {
            std::fprintf(stderr, "match loop mismatch case %u, wake %08x/%08x, bg %u/%u, tick %u/%u\n",
                         unsigned(trial), a.wake, b.wake, a.bg, b.bg, a.ticks, b.ticks);
            const auto byte = std::mismatch(a.ram.begin(), a.ram.end(), b.ram.begin()).first;
            if (byte != a.ram.end())
                std::fprintf(stderr, "first RAM difference %08x\n", unsigned(machine::kRamBase + (byte - a.ram.begin()) * 8));
            return 1;
        }
    }
    std::puts("13 match loop boundaries matched from the fight fixture");
    return 0;
}

#pragma once
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game
{
bool register_select_cursor(const SymbolLookup &, std::string &);
bool register_select_navigation(const SymbolLookup &, std::string &);
bool register_select_messages(const SymbolLookup &, std::string &);
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
bool register_images(const SymbolLookup &, std::string &);
} // namespace wwf::game

namespace select_bench
{
using namespace wwf;
using namespace game;
enum class Start { active, join, previous, expired, game_over, rumble };
enum class Input { manual, random, timeout, palette };
struct Run {
    machine::Machine m;
    std::vector<int> sounds;
    uint32_t proc, next, sp, input_tick = 0, confirmations = 0;
    bool setup(unsigned player, Start start, unsigned seed)
    {
        if (!m.load_state("ladder.state"))
            return false;
        game_ram_bytes = m.ram.data();
        auto &c = m.cpu;
        auto s = [&](const char *name) { return m.symbol(name); };
        c.st_rest &= ~GSP_ST_IE;
        gsp_native_clear();
        if (!call(&c, s("PUT_ADJ"), {{A0, eq::audit::ADJFREPL}, {A1, seed & 1}}) ||
            !call(&c, s("PUT_ADJ"), {{A0, eq::audit::ADJCSTRT}, {A1, seed ? 3u * seed : 1u}}))
            return false;
        proc = s("PRCSTR");
        while (proc < s("SPRCSTR") && rd_long(&c, proc + eq::mproc::PWAKE) != s("PROGRESS::STILL_PROGRESS.wake"))
            proc += eq::mproc::PRCSIZ;
        if (proc >= s("SPRCSTR"))
            return false;
        c.r[A13] = proc;
        c.r[A12] = rd_long(&c, proc + eq::mproc::PSPTR);
        c.r[A10] = player;
        sp = c.r[SP];
        const bool active = start == Start::active, previous = !active && start != Start::join;
        wr_word(&c, s("PSTATUS"), active ? 1 << player : 0);
        wr_word(&c, s("OLD_PSTATUS"), previous ? 1 << player : 0);
        wr_word(&c, s("no_pin_check"), seed % 3 == 0);
        wr_word(&c, s("current_round"), 1);
        wr_long(&c, s("MATCH_TIMERS") + player * 32, seed % 3 == 1 ? 30 : 0);
        wr_word(&c, s("are_we_waiting_f"), 0);
        wr_word(&c, s("time_out"), 0);
        wr_word(&c, s("active_flag"), 0);
        wr_word(&c, s("total_matches"), seed & 1);
        wr_word(&c, s("DONE_HOWARD"), 0);
        wr_long(&c, s("kp_p1cursor"), proc);
        wr_word(&c, proc + eq::mproc::PA11, 3);
        wr_long(&c, s("RAND"), (seed + 1) * 0x9b25ac71u);
        m.hcount_seed = 0xe14b938cu ^ seed;
        m.user = &sounds;
        m.sound_byte = [](void *p, int v) { static_cast<std::vector<int> *>(p)->push_back(v); };
        input_tick = confirmations = 0;
        sounds.clear();
        next = s("player_cursor");
        return true;
    }
    bool tick(unsigned player, Start start, Input input, unsigned seed, unsigned frame, bool cpp)
    {
        game_ram_bytes = m.ram.data();
        auto &c = m.cpu;
        auto s = [&](const char *name) { return m.symbol(name); };
        gsp_native_clear();
        if (cpp) {
            std::string error;
            if (!register_select_messages(s, error) || !register_select_navigation(s, error) ||
                !register_select_cursor(s, error) || !register_wrestle_leaves(s, error) || !register_images(s, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                return false;
            }
        }
        const unsigned decision = seed >= 3 ? 58u : 8u;
        if (frame == 3 || frame == decision + 4 || frame == decision + 10) {
            if (!call(&c, s("KIL1C"), {{A0, eq::game::HI_INPUT_PID + player}}))
                return false;
        }
        const auto held = s("switches_cur"), down = s("switches_down");
        for (auto addr : {held, down}) {
            wr_long(&c, addr, 0);
            wr_long(&c, addr + 32, 0);
        }
        if (frame == decision && (start == Start::join || start == Start::previous))
            wr_word(&c, s("PSTATUS"), 1u << player);
        const bool exit = frame == decision && (start == Start::expired || start == Start::game_over);
        if (start == Start::rumble && frame == decision) {
            wr_word(&c, s("OLD_PSTATUS"), 0);
            wr_word(&c, s("PSTATUS"), 0);
            wr_word(&c, s("rr_loss"), 1);
            wr_word(&c, s("cursor_procs"), 1);
        }
        if (start == Start::rumble && frame == decision + 6)
            wr_word(&c, s("PSTATUS"), 1u << player);
        if (exit) {
            wr_word(&c, s("OLD_PSTATUS"), 0);
            wr_word(&c, s("PSTATUS"), start == Start::expired ? 2u >> player : 0);
            wr_word(&c, s("rr_loss"), 0);
        }
        if (next == s("SELECT::__blk260.waitloop.wake")) {
            ++input_tick;
            if (seed == 2 && input_tick == 24)
                wr_word(&c, s("are_we_waiting_f"), 0xfffd);
            // The separate selection-screen process counts down the button lock every frame.
            const auto lock = static_cast<int32_t>(rd_word(&c, s("are_we_waiting_f")));
            if (lock > 0)
                wr_word(&c, s("are_we_waiting_f"), lock - 1);
            const auto joy = rd_word(&c, s("joy_offs") + 16 * player),
                       button = rd_word(&c, s("but_offs") + 16 * player);
            const auto extra = rd_word(&c, s("but_offs2") + 16 * player),
                       start_bit = rd_word(&c, s("start_offs") + 16 * player);
            if (input == Input::random && input_tick == 1) {
                gsp_wr(&c, held + joy, 4, 1);
                gsp_wr(&c, held + start_bit, 1, 1);
            }
            if (input == Input::manual) {
                static constexpr unsigned choices[] = {2, 1, 4, 8, 3, 12, 0};
                gsp_wr(&c, down + joy, 4, choices[(seed + input_tick / 3) % 7]);
            }
            if (input == Input::timeout && input_tick == 4)
                wr_word(&c, s("time_out"), 1);
            if (input == Input::palette || (input == Input::manual && input_tick >= 24)) {
                const auto buttons = 1u << (seed % 5);
                gsp_wr(&c, down + button, 3, 1);
                gsp_wr(&c, held + joy, 4, 2);
                gsp_wr(&c, held + button, 3, buttons & 7);
                const auto current = rd_word(&c, held + extra);
                gsp_wr(&c, held + extra, 5, (current & 7) | (buttons & 24));
            }
            wr_word(&c, s("PCNT"), seed + frame);
        }
        auto stop = exit ? s(start == Start::expired ? "SUCIDE" : "INIT_LADDER_TABLE") : s("PRCSLP");
        auto entry = next;
        if (!gsp_run_until(&c, next, stop)) {
            std::fprintf(stderr, "failed entry %08x pc %08x stop %08x\n", entry, c.pc, stop);
            return false;
        }
        next = exit ? stop : gsp_pop(&c);
        if (next == s("SELECT::__blk260.lp.wake"))
            ++confirmations;
        return c.r[SP] == sp - (exit && start == Start::game_over ? 32 : 0);
    }
};

inline bool compare(const Run &a, const Run &b)
{
    const auto &c = a.m.cpu, &d = b.m.cpu;
    if (a.next != b.next || c.r[A0] != d.r[A0] || !std::equal(c.r + A8, c.r + A14, d.r + A8) || a.sounds != b.sounds ||
        a.m.hcount_seed != b.m.hcount_seed || a.m.cmos != b.m.cmos) {
        std::fprintf(stderr, "next %08x/%08x A0 %x/%x sounds %zu/%zu\n", a.next, b.next, c.r[A0], d.r[A0],
                     a.sounds.size(), b.sounds.size());
        for (int i = A8; i <= A13; ++i)
            if (c.r[i] != d.r[i])
                std::fprintf(stderr, "A%d %x/%x\n", i, c.r[i], d.r[i]);
        return false;
    }
    auto same = [&](uint32_t first, uint32_t last) {
        const auto lo = (first - machine::kRamBase) / 8, hi = (last - machine::kRamBase) / 8;
        auto diff = std::mismatch(a.m.ram.begin() + lo, a.m.ram.begin() + hi, b.m.ram.begin() + lo);
        if (diff.first == a.m.ram.begin() + hi)
            return true;
        std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8 * (diff.first - a.m.ram.begin())),
                     *diff.first, *diff.second);
        return false;
    };
    return same(machine::kRamBase, a.proc + eq::mproc::PSDATA) && same(c.r[A12], a.sp - 8192) &&
           same(a.sp, machine::kRamEnd);
}

inline int flows(bool join)
{
    Run a{}, b{};
    std::string error;
    if (!a.m.init("../../xlat", error) || !b.m.init("../../xlat", error))
        return 2;
    unsigned count = 0;
    for (auto start : {Start::active, Start::join, Start::previous, Start::expired, Start::game_over, Start::rumble})
        for (unsigned player : {0u, 1u})
            for (auto input : {Input::manual, Input::random, Input::timeout, Input::palette})
                for (unsigned seed = 0; seed < 5; ++seed) {
                    if ((start != Start::active) != join || (join && input != Input::manual))
                        continue;
                    if (!a.setup(player, start, seed) || !b.setup(player, start, seed))
                        return 2;
                    bool finished = false;
                    for (unsigned f = 0; f < 512; ++f) {
                        if (!a.tick(player, start, input, seed, f, false) ||
                            !b.tick(player, start, input, seed, f, true) || !compare(a, b)) {
                            std::fprintf(stderr, "selection start=%d player=%u input=%d seed=%u frame=%u\n", int(start),
                                         player, int(input), seed, f);
                            return 1;
                        }
                        if (a.confirmations == 3 || a.next == a.m.symbol("SUCIDE") ||
                            a.next == a.m.symbol("INIT_LADDER_TABLE")) {
                            finished = true;
                            break;
                        }
                    }
                    if (!finished) {
                        std::fprintf(
                            stderr,
                            "selection did not finish start=%d player=%u input=%d seed=%u wake=%08x inputs=%u\n",
                            int(start), player, int(input), seed, a.next, a.input_tick);
                        return 1;
                    }
                    ++count;
                }
    std::printf("%u full player-selection paths match at every sleep and terminal transfer\n", count);
    return 0;
}
} // namespace select_bench

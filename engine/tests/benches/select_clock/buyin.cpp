#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_select_clock(const SymbolLookup &, std::string &);
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
bool asleep;
unsigned credits;
int sleep_gate(gsp_t *c) { asleep = true; c->pc = kGspBack; return 1; }
int die_gate(gsp_t *c) { asleep = false; c->pc = kGspBack; return 1; }
int read_credits(gsp_t *c) { c->r[A0] = credits; return returns(c); }

struct Result {
    std::vector<std::array<uint32_t, 43>> states;
    std::vector<uint8_t> ram, cmos;
    std::vector<uint16_t> palette;
    std::vector<int> sound;
};

bool run(machine::Machine &m, bool cpp, unsigned player, int cursors, bool join, bool accelerated, Result &out)
{
    if (!m.load_state("ladder.state")) return false;
    auto sym = [&](const char *name) { return m.symbol(name); };
    std::string error;
    gsp_native_clear();
    if (cpp && (!register_select_clock(sym, error) || !register_wrestle_leaves(sym, error))) return false;
    if (!gsp_native_register(sym("PRCSLP"), 1, sleep_gate, "bench sleep") ||
        !gsp_native_register(sym("SUCIDE"), 1, die_gate, "bench die") ||
        !gsp_native_register(sym("GET_CREDITS"), 1, read_credits, "bench coin input")) return false;
    auto &c = m.cpu;
    c.st_rest &= ~GSP_ST_IE;
    const auto process = sym("PRCSTR"), sp = c.r[SP];
    c.r[A13] = process;
    c.r[A12] = process + eq::mproc::PRCSIZ;
    c.r[A10] = player;
    const auto current = sym("switches_cur"), down = sym("switches_down");
    const auto start_bits = sym("start_offs"), button_bits = sym("but_offs");
    const auto status = sym("PSTATUS"), old = sym("OLD_PSTATUS"), loss = sym("rr_loss");
    const auto active = sym("active_flag"), pending = sym("cursor_procs"), exit = sym("blow_out");
    wr_word(&c, loss, cursors >= 0);
    wr_word(&c, pending, cursors >= 0 ? cursors : 0);
    wr_word(&c, old, 3);
    wr_word(&c, status, 1u << (player ^ 1u));
    wr_word(&c, active, 3);
    wr_word(&c, exit, 7);
    credits = 2;
    m.user = &out.sound;
    m.sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };
    const auto start = sym("buyin_counter"), wake = sym("SELECT::__blk370.loop.wake");
    auto entry = start;
    for (unsigned frame = 0; frame < 1024; ++frame) {
        for (auto addr : {current, down}) {
            wr_long(&c, addr, 0);
            wr_long(&c, addr + 32, 0);
        }
        if (accelerated) {
            // Spend all 25 start resets, try once more, then add credit and press the other start again.
            if ((frame >= 1 && frame <= 26) || frame == 28)
                gsp_wr(&c, down + rd_word(&c, start_bits + 16 * (player ^ (frame & 1))), 1, 1);
            if (frame == 27) ++credits;
            if (frame >= 30 && frame <= 37)
                gsp_wr(&c, current + rd_word(&c, button_bits + 16 * player), 1, 1);
            if (frame >= 38)
                gsp_wr(&c, down + rd_word(&c, button_bits + 16 * player), 1, 1);
        }
        if (join && frame == 40) wr_word(&c, status, 3);
        if (!gsp_run_until(&c, entry, kGspBack)) return false;
        const auto next = asleep ? gsp_pop(&c) : 0u;
        std::array<uint32_t, 43> state{};
        std::copy_n(c.r, 32, state.begin());
        state[32] = gsp_get_st(&c);
        state[33] = next;
        state[34] = rd_word(&c, old);
        state[35] = rd_word(&c, loss);
        state[36] = rd_word(&c, pending);
        state[37] = rd_word(&c, active);
        state[38] = rd_word(&c, exit);
        state[39] = rd_long(&c, c.r[A8] + eq::display::OIMG);
        state[40] = rd_long(&c, process + eq::mproc::PRCSIZ - 64);
        state[41] = rd_long(&c, process + eq::mproc::PRCSIZ - 32);
        state[42] = unsigned(out.sound.size());
        out.states.push_back(state);
        if (!asleep || next != wake) break;
        entry = next;
    }
    if (!cpp && asleep) return false;
    if (cpp && !gsp_native_find(start)->calls) return false;
    out.ram = m.ram;
    const auto top = out.ram.begin() + (sp - machine::kRamBase) / 8;
    std::fill(top - 256, top, 0);
    out.cmos = m.cmos;
    out.palette = m.colram;
    return true;
}
} // namespace

int check_buyin()
{
    wwf::machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    for (unsigned player : {0u, 1u}) for (int cursors : {-1, 0, 1})
        for (bool join : {false, true}) for (bool accelerated : {false, true}) {
            Result a, b;
            if (!run(m, false, player, cursors, join, accelerated, a) ||
                !run(m, true, player, cursors, join, accelerated, b)) return 2;
            if (a.states == b.states && a.ram == b.ram && a.cmos == b.cmos &&
                a.sound == b.sound && a.palette == b.palette) continue;
            std::fprintf(stderr, "continue player %u cursors %d join %d buttons %d: %zu/%zu steps\n",
                         player, cursors, join, accelerated, a.states.size(), b.states.size());
            for (size_t i = 0; i < std::min(a.states.size(), b.states.size()); ++i) {
                if (a.states[i] == b.states[i]) continue;
                for (size_t j = 0; j < a.states[i].size(); ++j) if (a.states[i][j] != b.states[i][j])
                    std::fprintf(stderr, "step %zu field %zu: %08x/%08x\n", i, j, a.states[i][j], b.states[i][j]);
                break;
            }
            if (a.ram != b.ram) {
                const auto diff = std::mismatch(a.ram.begin(), a.ram.end(), b.ram.begin());
                std::fprintf(stderr, "RAM %08x: %02x/%02x\n", unsigned(wwf::machine::kRamBase + 8*(diff.first-a.ram.begin())), *diff.first, *diff.second);
            }
            return 1;
        }
    return 0;
}

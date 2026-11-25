#include "machine/machine.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <random>
namespace wwf::game
{
bool register_camera(const native::SymbolLookup &, std::string &);
}
int check_camera()
{
    using namespace wwf;
    namespace P = eq::plyr;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) {
        puts(error.c_str());
        return 2;
    }
    auto sym = [&](const char *n) { return m.symbol(n); };
    auto &c = m.cpu;
    auto word = [&](uint32_t a, uint32_t v) { gsp_wr(&c, a, 16, v); };
    auto lng = [&](uint32_t a, uint32_t v) { gsp_wr(&c, a, 32, v); };
    constexpr uint32_t sp = machine::kRamEnd - 256, base = machine::kRamBase + 0x180000;
    std::mt19937 rng(1995);
    unsigned total = 0;
    auto compare = [&]() {
        auto initial = m.ram;
        c.fs[0] = 16;
        c.fe[0] = 1;
        c.fs[1] = 32;
        c.fe[1] = 0;
        c.r[GSP_SP] = sp;
        for (int i = 8; i <= 13; i++)
            c.r[i] = rng();
        const auto cpu = c;
        gsp_native_clear();
        if (!gsp_call(&c, sym("scroll_world"))) return false;
        auto expected = m.ram;
        auto end = c;
        std::copy(initial.begin(), initial.end(), m.ram.begin());
        c = cpu;
        if (!game::register_camera(sym, error) || !gsp_call(&c, sym("scroll_world"))) return false;
        if (gsp_native_find(sym("scroll_world"))->calls != 1 || end.pc != c.pc || end.r[GSP_SP] != c.r[GSP_SP])
            return false;
        for (int i = 8; i <= 13; i++)
            if (end.r[i] != c.r[i]) return false;
        for (size_t i = 0; i < expected.size(); ++i) {
            uint32_t addr = machine::kRamBase + static_cast<uint32_t>(i) * 8;
            if (addr >= sp - 5 * 32 && addr < sp) continue; // return PC and original's four saved registers
            if (expected[i] != m.ram[i]) {
                printf("case %u: mismatch at %08x, original %02x new %02x\n", total, addr, expected[i], m.ram[i]);
                return false;
            }
        }
        ++total;
        return true;
    };
    for (unsigned n = 0; n < 512; ++n) {
        std::fill(m.ram.begin(), m.ram.end(), 0);
        unsigned type = n % 16;
        word(sym("in_finish_move"), type == 14);
        word(sym("HALT"), type == 15);
        word(sym("royal_rumble"), type < 5);
        word(sym("PSTATUS"), type < 8 ? 0 : type < 12 ? 1 : type == 12 ? 2 : 3);
        word(sym("NUM_OPPS"), n % 4 + 1);
        uint32_t left = (0x12f + (n % 3) * (0x648 - 0x12f) / 2) * 65536u;
        uint32_t top = (n % 2 ? 0x97u : 0x80u) * 65536;
        lng(sym("WORLDTLX"), left);
        lng(sym("WORLDTLY"), top);
        for (unsigned i = 0; i < 7; i++) {
            uint32_t w = base + i * 0x1800;
            bool active = type < 5 || (type != 5 && (i < 2 || i != n % 7));
            lng(sym("process_ptrs") + 32 * i, active ? w : 0);
            word(w + P::PLYRNUM, i);
            word(w + P::PLYR_SIDE, i < 2);
            word(w + P::CLOSEST_NUM, 2 + n % 3);
            word(w + P::INRING, (n % 3) ? 1 : i % 2);
            bool dead = type == 6 || (type < 5 && i >= type);
            word(w + P::PLYRMODE, dead && i % 2 == 0 ? P::MODE_DEAD : 0);
            word(w + P::I_WILL_DIE, dead && i % 2 != 0);
            uint32_t x = left + 200 * 65536u + (n % 2 ? 20u : -20u) * 65536 + (n / 16) % 3 - 1;
            if (n & 32) x = rng();
            uint32_t y = rng(), z = rng();
            lng(sym("wrestler_x") + 32 * i, x);
            lng(sym("wrestler_y") + 32 * i, y);
            lng(sym("wrestler_z") + 32 * i, z);
            lng(w + P::OBJ_XPOS, left + ((i % 2) ? 460 : -60) * 65536u + (n / 16) % 3 - 1);
            lng(w + P::OBJ_YPOS, y + 65536);
            lng(w + P::OBJ_ZPOS, z + 65536);
            word(w + P::SCROLL_Y, n - 200);
            word(w + P::STATUS_FLAGS, (i % 3 == n % 3) ? P::M_SCROLL_CTRL : 0);
        }
        if (!compare()) {
            fprintf(stderr, "failed case %u: %s\n", n, error.c_str());
            return 1;
        }
    }
    printf("%u single-call comparisons passed\n", total);
    puts(native::report().c_str());
    return 0;
}

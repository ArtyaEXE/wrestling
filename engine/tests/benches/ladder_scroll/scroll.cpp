#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace wwf::game;

struct Result {
    std::vector<uint8_t> ram;
    std::array<uint32_t, 6> process;
    uint32_t sp, random;
    std::vector<int> sound;
    bool operator==(const Result &b) const {
        return ram == b.ram && process == b.process && sp == b.sp && random == b.random && sound == b.sound;
    }
};

// Use the original's active ladder and sprite pool so both animation scripts can run to completion.
bool run(machine::Machine &m, bool pair, unsigned character, uint32_t ticks, bool pressed, Result &out)
{
    if (!m.load_state("ladder.state")) return false;
    auto &c = m.cpu;
    c.st_rest &= ~GSP_ST_IE;
    auto sym = [&](const char *name) { return m.symbol(name); };
    const auto player = rd_long(&c, sym("process_ptrs"));
    if (!player) return false;
    wr_word(&c, player + eq::plyr::WRESTLERNUM, character);
    c.r[A13] = player;
    c.r[A2] = sym("standing_addr");
    c.r[A8] = ticks;
    c.r[A9] = 4u << 16;
    wr_long(&c, sym("TEMP_SPEED"), 7u << 16);
    auto switches = sym("switches_cur");
    wr_long(&c, switches, 0);
    wr_long(&c, switches + 32, 0);
    gsp_wr(&c, switches + rd_word(&c, sym("but_offs")), 3, pressed);
    out.sound.clear();
    m.user = &out.sound;
    m.sound_byte = [](void *p, int byte) { static_cast<std::vector<int> *>(p)->push_back(byte); };
    const uint32_t sp = c.r[SP];
    if (!gsp_call(&c, sym(pair ? "start_them_doing_stuff" : "SET_SCROLL_SPEED")) || c.r[SP] != sp) return false;
    out.ram = m.ram;
    // CALLA and direct C++ calls leave different data in discarded system stack slots.
    const size_t stack_end = (sp - machine::kRamBase) / 8;
    std::fill(out.ram.begin() + stack_end - 1024, out.ram.begin() + stack_end, 0);
    std::copy_n(c.r + A8, out.process.size(), out.process.begin());
    out.random = m.hcount_seed;
    out.sp = c.r[SP];
    return true;
}
} // namespace

int check_scroll()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    std::vector<Result> original;
    for (bool cpp : {false, true}) {
        gsp_native_clear();
        if (cpp && !native::register_all([&](const char *n) { return m.symbol(n); }, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 2;
        }
        size_t index = 0;
        for (unsigned character : {0u, 2u, 6u, 8u}) {
            for (bool pair : {false, true}) {
                for (uint32_t ticks : {0x80000000u, 0xfffffff0u, 0xffffffffu, 0u, 1u, 4u, 15u, 16u, 17u}) {
                    for (bool pressed : {false, true}) {
                        if (pair && (ticks || pressed)) continue;
                        Result r;
                        if (!run(m, pair, character, ticks, pressed, r) || (cpp && !(r == original[index]))) {
                            std::fprintf(stderr, "ladder scroll mismatch: cpp=%d pair=%d wrestler=%u ticks=%08x button=%d\n",
                                         cpp, pair, character, ticks, pressed);
                            return 1;
                        }
                        if (!cpp) original.push_back(std::move(r));
                        ++index;
                    }
                }
            }
        }
        if (cpp && (!gsp_native_find(m.symbol("SET_SCROLL_SPEED"))->calls ||
                    !gsp_native_find(m.symbol("start_them_doing_stuff"))->calls)) return 2;
    }
    std::printf("%zu ladder animation and scroll calls matched through return\n", original.size());
    return 0;
}

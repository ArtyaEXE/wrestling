#include "machine/machine.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder_logos(const native::SymbolLookup &, std::string &);
bool register_ladder_blocks(const native::SymbolLookup &, std::string &);
} // namespace wwf::game
int check_logo()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    auto *mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                             [&](auto &x) { return x.start <= sym("INIT_BLOC") && sym("INIT_BLOC") < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto slots = sym("PAL_BLOC_START"), table = sym("INIT_BLOC_TAB"), alloc = sym("pal_getf");
    auto run = [&] {
        for (unsigned i = 0; i < 1200 && c.pc != kGspBack && !c.stop; ++i) {
            if (c.pc == alloc) {
                c.r[0] = native::mov(&c, 0x700u + ((c.r[0] >> 5) & 0x7ffu));
                c.pc = gsp_pop(&c);
            } else if (mod->start <= c.pc && c.pc < mod->end)
                mod->fn(&c);
            else
                return false;
        }
        return c.pc == kGspBack && !c.stop;
    };
    unsigned count = 0;
    const auto addr = sym("SETUP_LOGOS");
    for (unsigned pos = 0; pos < 4; pos++)
        for (unsigned kind = 0; kind < 2; kind++)
            for (unsigned n : {1u, 2u, 3u})
                for (unsigned pic : {0u, 4u, 7u})
                    for (unsigned belt : {0u, 1u})
                        for (unsigned last : {0u, 1u})
                            for (unsigned flag : {0x30u, 0xf0000030u}) {
                                c = blank;
                                std::fill(m.ram.begin(), m.ram.end(), 0x5a);
                                for (int r = 0; r < 32; r++)
                                    c.r[r] = 0x1234056u + r * 17u;
                                const auto match = sym("LADDER") + (last ? 6 : 3) * 32;
                                gsp_wr(&c, sym("CURRENT_LADDER"), 32, match);
                                gsp_wr(&c, match, 32, (n << 24) | (6u << 16) | (3u << 8) | pic);
                                gsp_wr(&c, sym("NUM_OPPS"), 16, n);
                                gsp_wr(&c, sym("PSTATUS"), 16, pos);
                                gsp_wr(&c, sym("royal_rumble"), 16, kind);
                                gsp_wr(&c, sym("index1"), 16, pic);
                                gsp_wr(&c, sym("index2"), 16, 7 - pic);
                                gsp_wr(&c, sym("belt_type"), 16, belt);
                                for (unsigned i = 0; i < 26; i++)
                                    gsp_wr(&c, slots + i * 64, 32, 0);
                                c.r[2] = sym("PROG_BLOC_START") + 10 * 192;
                                c.r[12] = 0x01230000;
                                c.r[15] = 0x01278000;
                                gsp_set_st(&c, flag);
                                gsp_wr(&c, c.r[15], 32, kGspBack);
                                c.pc = addr;
                                c.budget = 100000;
                                auto initial = c;
                                auto ram = m.ram;
                                gsp_native_clear();
                                if (!run()) return 2;
                                auto wanted = c;
                                auto expected = m.ram;
                                std::copy(ram.begin(), ram.end(), m.ram.begin());
                                c = initial;
                                if (!game::register_ladder_blocks(sym, error) ||
                                    !game::register_ladder_logos(sym, error)) {
                                    puts(error.c_str());
                                    return 2;
                                }
                                if (!run()) return 2;
                                if (!gsp_native_find(addr)->calls || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                                    gsp_get_st(&c) != gsp_get_st(&wanted) || m.ram != expected) {
                                    printf("mismatch addr=%x pos=%u kind=%u pic=%u flags=%x/%x ram=%d\n", addr,
                                           pos, kind, pic, gsp_get_st(&c), gsp_get_st(&wanted), m.ram == expected);
                                    for (int r = 0; r < 32; r++)
                                        if (c.r[r] != wanted.r[r])
                                            printf("r%d %08x/%08x\n", r, c.r[r], wanted.r[r]);
                                    return 1;
                                }
                                ++count;
                            }
    printf("%u complete calls match RAM, all registers, flags and return PC\n", count);
    return 0;
}

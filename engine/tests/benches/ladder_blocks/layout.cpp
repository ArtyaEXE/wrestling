#include "machine/machine.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder_blocks(const native::SymbolLookup &, std::string &);
}
int check_layout()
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
    for (auto addr : {sym("INIT_BLOC"), sym("INIT_BLOC_STUFF"), sym("GET_PAL_BLOC")})
        for (unsigned pos : {0u, 1u, 13u, 25u, 26u})
            for (unsigned kind = 0; kind < 4; kind++)
                for (unsigned pic : {0u, 3u, 9u})
                    for (unsigned flag : {0x30u, 0xf0000030u}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x5a);
                        for (int r = 0; r < 32; r++)
                            c.r[r] = 0x1234056u + r * 17u;
                        const auto image = gsp_rd(&c, table + 64 * pic, 32);
                        const auto pal = gsp_rd(&c, image + eq::sys::ICMAP, 32);
                        for (unsigned i = 0; i < 26; i++) {
                            uint32_t val = 0x6300u + i * 32;
                            if (i == pos) val = kind % 2 ? pal : 0;
                            if (i > pos && kind >= 2) val = kind % 2 ? 0 : pal;
                            gsp_wr(&c, slots + i * 64, 32, val);
                        }
                        c.r[0] = pal;
                        c.r[1] = image;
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
                        if (!game::register_ladder_blocks(sym, error)) {
                            puts(error.c_str());
                            return 2;
                        }
                        if (!gsp_native_register(alloc, 1, [](gsp_t *cpu) {
                            cpu->r[0] = native::mov(cpu, 0x700u + ((cpu->r[0] >> 5) & 0x7ffu));
                            return game::returns(cpu);
                        }, "test palette allocation")) return 2;
                        if (!run()) return 2;
                        // Compare all live memory. Discarded call slots contain different return addresses.
                        const auto sp = (initial.r[game::SP] - machine::kRamBase) / 8;
                        std::copy(expected.begin() + sp - 64, expected.begin() + sp, m.ram.begin() + sp - 64);
                        if (!gsp_native_find(addr)->calls || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                            gsp_get_st(&c) != gsp_get_st(&wanted) || m.ram != expected) {
                            printf("mismatch addr=%x pos=%u kind=%u pic=%u flags=%x/%x ram=%d\n", addr, pos, kind,
                                   pic, gsp_get_st(&c), gsp_get_st(&wanted), m.ram == expected);
                            for (int r = 0; r < 32; r++)
                                if (c.r[r] != wanted.r[r]) printf("r%d %08x/%08x\n", r, c.r[r], wanted.r[r]);
                            return 1;
                        }
                        ++count;
                    }
    printf("%u complete calls match RAM, all registers, flags and return PC\n", count);
    return 0;
}

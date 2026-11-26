#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace wwf::game { bool register_crowd_animation(const SymbolLookup &, std::string &); }

int check_spectator()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s){ return m.symbol(s); };
    unsigned cases = 0;
    for (auto entry : {"DO_JASON_CROWD", "DO_TONY_CROWD", "DO_VOGEL_CROWD"})
        for (auto status : {eq::game::INPREGAME2, eq::game::INGAME, eq::game::INAMODE})
            for (unsigned flag : {0u, 0xf0000000u}) {
                std::vector<uint8_t> expected;
                std::array<uint32_t, 32> regs{};
                uint32_t st = 0;
                for (bool cpp : {false,true}) {
                    if (!m.load_state("ladder.state")) return 2;
                    auto &c = m.cpu;
                    c.st_rest &= ~GSP_ST_IE;
                    c.r[A13] = sym("PRCSTR");
                    c.r[A0] = rd_long(&c, sym("OBJLST"));
                    wr_word(&c, sym("GAMSTATE"), status);
                    gsp_set_st(&c, (gsp_get_st(&c) & 0x0fffffffu) | flag);
                    gsp_native_clear();
                    if (cpp && !register_crowd_animation(sym, error)) return 2;
                    if (!call(&c, sym(entry))) return 2;
                    const auto sp = (c.r[SP] - machine::kRamBase) / 8;
                    if (!cpp) {
                        expected = m.ram;
                        std::copy_n(c.r, 32, regs.begin());
                        st = gsp_get_st(&c);
                    } else if (!std::equal(regs.begin(), regs.end(), c.r) || st != gsp_get_st(&c) ||
                               !std::equal(m.ram.begin(),m.ram.begin()+sp-64,expected.begin()) ||
                               !std::equal(m.ram.begin()+sp,m.ram.end(),expected.begin()+sp)) {
                        std::fprintf(stderr, "spectator %s state=%x flags=%x/%x\n", entry,status,st,gsp_get_st(&c));
                        return 1;
                    }
                }
                ++cases;
            }
    std::printf("%u spectator spawns match the child registers, process lists and caller\n", cases);
    return 0;
}

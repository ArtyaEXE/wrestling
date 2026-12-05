#include "../machine_compare.h"
#include "game/lifebar.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
namespace L = eq::lifebar_asm;
}

int check_meters()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned runs = 0;
    for (unsigned player : {0u, 1u, 2u, 6u, 0xfffffffeu})
        for (unsigned value : {0u, 1u, 15u, 16u, 17u, 163u, 0x8000u, 0xffffu})
            for (unsigned mode = 0; mode < 8; ++mode)
                for (const char *name : {"get_health", "CHECK_COMBO_GO"}) {
                    for (auto *m : {&a,&b}) {
                        auto &c = m->cpu;
                        gsp_native_clear();
                        game_ram_bytes = m->ram.data();
                        std::fill(m->ram.begin(), m->ram.end(), 0);
                        gsp_set_st(&c, 0xf0000030);
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x83a10000u + i * 31;
                        c.r[SP] = eq::sys::STCKST;
                        c.fs[1] = mode & 4 ? 16 : 32;
                        auto sym = [&](const char *n) { return m->symbol(n); };
                        const auto table = sym("life_data"), proc = sym("PRCSTR");
                        c.r[A1] = player;
                        c.r[A8] = proc;
                        wr_word(&c, proc + eq::plyr::PLYRNUM, player);
                        wr_word(&c, sym("royal_rumble"), mode & 1);
                        wr_word(&c, sym("instant_combos_on"), mode & 2);
                        wr_word(&c, table + L::PLT_COMBO_SIZE, value ^ 0x11);
                        wr_word(&c, table + player * L::PLT_SIZE + L::PLT_LIFE, value == 163 ? 0u : value ^ 0x20u);
                        wr_word(&c, table + player * L::PLT_SIZE + L::PLT_COMBO_SIZE, value);
                        const auto entry = sym(name);
                        if (m == &b && !register_life_data(sym, error)) return 2;
                        if (!gsp_call(&c, entry)) return m == &a ? 2 : 1;
                        if (m == &b && !gsp_native_find(entry)->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b)) {
                        std::fprintf(stderr,"%s player %u value %x mode %u ST %08x/%08x\n",
                                     name,player,value,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                        return 1;
                    }
                    ++runs;
                }
    std::printf("%u health and combo meter queries matched\n", runs);
    return 0;
}

#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

int check_durations()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned cases = 0;
    for (unsigned player : {0u,1u,2u,6u,~0u})
        for (unsigned switches : {0u,1u,2u,4u,8u,16u,0x15u,0x1fu,0xffffu})
            for (unsigned seed : {0u, 0x7ffeu, 0xffffu}) {
                for (auto *m : {&a,&b}) {
                    auto sym = [&](const char *n){return m->symbol(n);};
                    auto &c = m->cpu;
                    game_ram_bytes = m->ram.data();
                    gsp_set_st(&c, seed ? 0xf0000030 : 0x10);
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12345600 + i;
                    c.r[SP] = eq::sys::STCKST;
                    c.r[A13] = sym("SPRCSTR");
                    wr_word(&c, c.r[A13] + P::PLYRNUM, player);
                    wr_word(&c, c.r[A13] + P::BUT_VAL_CUR, switches);
                    wr_word(&c, c.r[A13] + P::STICK_VAL_CUR, switches ^ 0xb);
                    unsigned n = 0;
                    for (auto name : {"punch_dtime1","block_dtime1","powerp_dtime1","kick_dtime1","powerk_dtime1",
                                      "up_dtime1","down_dtime1","left_dtime1","right_dtime1"})
                        wr_word(&c, sym(name) + player * 16, seed + n++);
                }
                for (auto name : {"update_joy_dtime", "get_punch_dtime", "get_block_dtime", "get_powerp_dtime",
                                  "get_kick_dtime","get_powerk_dtime"}) {
                    for (auto *m : {&a,&b}) {
                        auto sym = [&](const char *n){return m->symbol(n);};
                        gsp_native_clear();
                        game_ram_bytes = m->ram.data();
                        auto &c = m->cpu;
                        c.r[A0] = player;
                        const auto entry = sym(name);
                        if (m == &b && !register_wrestle_leaves(sym,error)) return 2;
                        if (!call(&c,entry)) return m == &a ? 2 : 1;
                        if (m == &b && !gsp_native_find(entry)->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b)) {
                        std::fprintf(stderr,"%s player %u switches %x seed %x ST %08x/%08x\n",name,player,
                                     switches,seed,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                        return 1;
                    }
                    ++cases;
                }
            }
    std::printf("%u held-input updates and timer queries matched\n", cases);
    return 0;
}

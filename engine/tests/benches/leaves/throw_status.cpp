#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

int check_throw_status()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned cases = 0;
    for (const char *entry : {"spunch_delay","HRTSEQ4::choose_2or4","RZRSEQ4::choose_2or4",
                              "SHNSEQ4::choose_2or4","__blk517#choose_2or4"}) {
        const bool timed = std::string(entry) == "spunch_delay";
        for (unsigned setup = 0; setup < (timed ? 16u : 4u); ++setup)
            for (unsigned value : {0u,1u,2u,119u,120u,121u,0x80000000u,~0u})
                for (unsigned mode : {0u, 0x200u, 0x8000u, 0xffffu}) {
                    for (auto *m : {&a,&b}) {
                        auto &c = m->cpu;
                        gsp_native_clear();
                        game_ram_bytes = m->ram.data();
                        gsp_set_st(&c, setup & 1 ? 0xf0000030 : 0x30);
                        for (unsigned r = 0; r < 32; ++r) c.r[r] = 0xabc08000 + r;
                        c.r[SP] = eq::sys::STCKST;
                        auto sym = [&](const char *n){return m->symbol(n);};
                        c.r[A13] = sym("SPRCSTR");
                        const auto tick = setup & 8 ? 23u : 0x10037u;
                        wr_word(&c, c.r[A13] + P::ANIMODE, mode);
                        wr_word(&c, c.r[A13] + P::NEW_FACING_DIR, value);
                        wr_long(&c, c.r[A13] + P::LAST_SPUNCH, tick - value);
                        wr_long(&c, sym("PCNT"), tick);
                        wr_word(&c, sym("NUM_OPPS"), setup & 2 ? 2 : 1);
                        wr_word(&c, sym("royal_rumble"), setup & 1);
                        wr_word(&c, sym("PSTATUS"), setup & 4 ? 3 : 1);
                        if (m == &b && !register_anim(sym,error)) return 2;
                        const auto addr = sym(entry);
                        if (!call(&c,addr)) return m == &a ? 2 : 1;
                        if (m == &b && !gsp_native_find(addr)->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b)) {
                        std::fprintf(stderr,"%s setup %u value %08x mode %04x ST %08x/%08x\n",
                                     entry,setup,value,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                        return 1;
                    }
                    ++cases;
                }
    }
    std::printf("%u direction and repeat-fling status callbacks matched\n",cases);
    return 0;
}

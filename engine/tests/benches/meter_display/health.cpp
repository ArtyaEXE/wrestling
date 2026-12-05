#include "../machine_compare.h"
#include "game/lifebar.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
namespace L = eq::lifebar_asm;
}
int check_health()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases = 0;
    for (const char *name : {"inc_life","update_meter"})
        for (unsigned number : {0u,1u,2u,6u}) for (unsigned mode = 0; mode < 16; ++mode)
            for (unsigned goal : {0u,1u,75u,163u,0x7fffu,0x8000u})
                for (unsigned difference : {0u,1u,2u,7u,0xffffu,0xfffcu}) {
                    for (auto *m : {&a,&b}) {
                        auto &c = m->cpu; gsp_native_clear(); game_ram_bytes = m->ram.data();
                        auto sym = [&](const char *n){return m->symbol(n);};
                        gsp_set_st(&c, mode & 1 ? 0xf0000030 : 0x30);
                        for (unsigned i=0; i<32; ++i) c.r[i]=0xe146f200 + i;
                        c.r[SP] = eq::sys::STCKST;
                        const auto side = mode & 1;
                        c.r[A0] = *name == 'i' ? number : side;
                        const auto life = sym("life_data") + number * L::PLT_SIZE, meter = sym("meter_data") + side * L::MD_SIZE;
                        const auto object = sym("OBJSTR") + side * eq::display::OBSIZ, proc = sym("SPRCSTR");
                        wr_word(&c,life + L::PLT_LIFE, goal);
                        wr_word(&c,life + L::PLT_CLIFE, goal + difference);
                        wr_word(&c,meter + L::MD_LINK, number);
                        wr_long(&c,meter + L::MD_LIFE, object);
                        wr_word(&c,object + eq::display::OFLAGS, mode & 8 ? 0x8080 : 0);
                        wr_word(&c,object + eq::display::OFSET, 0x0318);
                        wr_long(&c,sym("process_ptrs") + number * 32, proc);
                        wr_word(&c,proc + eq::plyr::OUTSIDE_ALONE, mode & 2);
                        wr_word(&c,sym("ROLLING_COUNT"), difference);
                        wr_long(&c,sym("WHICH_SCREEN"), mode & 4 ? sym("DUMRETS") : sym("select_screen"));
                        if (m == &b && !register_meter_display(sym,error)) return 2;
                        const auto entry = sym(name);
                        if (!call(&c,entry)) return m == &a ? 2 : 1;
                        if (m == &b && !gsp_native_find(entry)->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b)) {
                        std::fprintf(stderr,"%s player %u mode %u life %u delta %04x flags %08x/%08x\n",
                                     name,number,mode,goal,difference,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                        std::fprintf(stderr,"A0 %08x/%08x A1 %08x/%08x A6 %08x/%08x A8 %08x/%08x A14 %08x/%08x\n",
                            a.cpu.r[A0],b.cpu.r[A0],a.cpu.r[A1],b.cpu.r[A1],a.cpu.r[A6],b.cpu.r[A6],
                            a.cpu.r[A8],b.cpu.r[A8],a.cpu.r[A14],b.cpu.r[A14]); return 1;
                    }
                    ++cases;
                }
    std::printf("%u health smoothing and sprite visibility updates matched\n",cases);
    return 0;
}

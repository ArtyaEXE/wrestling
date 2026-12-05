#include "../machine_compare.h"
#include "game/display.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
bool register_screen_transition(const SymbolLookup &, std::string &);
}

int check_pixel_setup()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (auto name : {"clear_objs","ZERO_BITS","SET_UP_PIXEL_WIPE","RESET_FROM_PIXEL_WIPE"})
        for (auto module : {"ATTRACT::hstd_mod","logo_mod","coinin_mod"}) for (auto pattern : {0x1357u,0xffffu})
            for (unsigned depth : {0u,96u}) {
                for (auto *m : {&a,&b}) {
                    if (!m->load_state("ladder.state")) return 2;
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto &c = m->cpu;
                    auto sym = [&](const char *n){ return m->symbol(n); };
                    c.st_rest &= ~GSP_ST_IE;
                    c.r[SP] -= depth;
                    c.c = depth != 0;
                    for (auto variable : {"HALT","dtype","IRQSKYE","special_screen","dpageflip"})
                        wr_word(&c,sym(variable),pattern);
                    for (auto variable : {"WORLDTLX","WORLDTLY","WORLDTL","SCROLLX","SCROLLY","dcode_p",
                                          "SCRNLR","SCRNTL","DMAQCUR"})
                        wr_long(&c,sym(variable),pattern*0x10001u);
                    for (unsigned i=0; i<10000; i+=16) wr_word(&c,sym("BAKBITS")+i,pattern+i);
                    for (unsigned i=0; i<eq::display::NOBJ; ++i)
                        wr_long(&c,sym("OBJSTR")+i*eq::display::OBSIZ,pattern+i);
                    if (std::string(name) == "ZERO_BITS" && depth) c.fs[0] = pattern == 0xffff ? 8 : 5;
                    if (m == &b && (!register_display_dma(sym,error) || !register_screen_transition(sym,error))) return 2;
                    if (!call(&c,sym(name),{{A0,sym(module)}})) return m == &a ? 2 : 1;
                    if (m == &b && (!gsp_native_find(sym(name)) || !gsp_native_find(sym(name))->calls)) return 2;
                }
                if (!machine_comparison::same(a,b) || a.fb != b.fb || a.cmos != b.cmos ||
                    !std::equal(a.dma,a.dma+16,b.dma) || !std::equal(std::begin(a.cpu.io),std::end(a.cpu.io),std::begin(b.cpu.io))) {
                    std::fprintf(stderr,"%s %s pattern %x depth %u ST %08x/%08x\n",
                                 name,module,pattern,depth,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                    return 1;
                }
            }
    return 0;
}

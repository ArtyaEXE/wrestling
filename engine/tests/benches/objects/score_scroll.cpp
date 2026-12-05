#include "../machine_compare.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include <array>

int check_score_scroll()
{
    using namespace wwf;
    using namespace game;
    namespace D = eq::display;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    if (!b.bind_object_pool(error)) return 2;
    const std::array<uint32_t,6> y_values{0xffe1ffffu,0xffe20000u,0xffe20001u,0x80000000u,0x7fffffffu,0u};
    const std::array<uint32_t,6> layers{0x1797,0x1798,0x1799,0xffff,0,0x8000};
    for (auto name : {"STOP_ALL_OBJS","MOVE_ALL_OBJS_UP","DELETE_ANY_OFF_TOP"})
        for (unsigned count : {0u,1u,2u,6u}) for (unsigned offset = 0; offset < 6; ++offset)
            for (unsigned palette_mask : {0u,0x15u,0x3fu}) {
                for (auto *m : {&a,&b}) {
                    if (!m->load_state("ladder.state")) return 2;
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *n){ return m->symbol(n); };
                    auto &c=m->cpu;
                    c.st_rest &= ~GSP_ST_IE;
                    if (!call(&c,sym("pal_getf"),{{A0,sym("RUBYPAL")}})) return 2;
                    const auto ruby = c.r[A0], first = sym("OBJSTR");
                    wr_long(&c,sym("OBJLST"),count ? first : 0);
                    wr_long(&c,sym("OFREE"),first+8*D::OBSIZ);
                    for (unsigned i=0; i<count; ++i) {
                        const auto slot=first+i*D::OBSIZ;
                        wr_long(&c,slot,i+1<count ? slot+D::OBSIZ : 0);
                        wr_long(&c,slot+D::OYVAL,y_values[(offset+i)%6]);
                        wr_long(&c,slot+D::OYVEL,0x12345600u+i);
                        wr_word(&c,slot+D::OZPOS,layers[(offset+i)%6]);
                        wr_word(&c,slot+D::OPAL,ruby+!(palette_mask & (1u<<i)));
                    }
                    c.c=offset&1;
                    if (m==&b && !register_object_lists(sym,error)) return 2;
                    if (!call(&c,sym(name))) return m==&a ? 2 : 1;
                    if (m==&b && (!gsp_native_find(sym(name)) || !gsp_native_find(sym(name))->calls)) return 2;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr,"%s sprites %u offset %u palette mask %u ST %08x/%08x\n",
                                 name,count,offset,palette_mask,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                    return 1;
                }
            }
    return 0;
}

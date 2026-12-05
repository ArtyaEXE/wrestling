#include "../machine_compare.h"
#include "game/background.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace B = eq::bakgnd_asm;
namespace D = eq::display;
using Errors = std::vector<std::array<uint32_t,2>>;
Errors *current;
int diagnostic(gsp_t *c) { current->push_back({c->r[A1],c->r[A2]}); return 0; }
}

int check_sprites()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto initial=a.ram;
    unsigned cases=0, back=0, front=0, children=0, reports=0;
    constexpr unsigned depths[]={0,23,79,80,85,86,87,88,89,90,99,100,103,106,107,120};
    for (auto z : depths) for (unsigned mode=0;mode<32;++mode) for (unsigned flags=0;flags<8;++flags) {
        Errors log[2];
        for (auto *m : {&a,&b}) {
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
            gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
            for (unsigned i=0;i<32;++i) c.r[i]=0x81247000+i;
            const auto map=sym("SPRCSTR"), images=map+1024, palettes=map+8192;
            const auto bits=sym("BAKBITS")+(mode%5)*8;
            const auto obj=rd_long(&c,sym("OFREE")), parent=rd_long(&c,sym("ACTIVE"));
            if (!obj || !parent) return 2;
            const auto bank=(mode+3)%16, index=flags+2, palette=(mode^flags)&15;
            wr_word(&c,map,(z<<8)|(flags<<4)|palette);
            wr_word(&c,map+B::MAP_HDR,(bank<<12)|index);
            wr_word(&c,map+B::MAP_X,0x7ffe + mode); wr_word(&c,map+B::MAP_X+16,0xfffd+flags);
            const auto image=images+index*80;
            wr_long(&c,image,0x123401fc^mode); wr_long(&c,image+32,0x76540123^flags);
            wr_word(&c,image+B::MAP_CTRL,0x1108|(mode&1));
            wr_long(&c,palettes+(bank*16+palette)*32,mode&2 ? 0 : sym("RUBYPAL"));
            gsp_wr(&c,bits,8,0x35);
            wr_long(&c,sym("BAKLST"),0); wr_long(&c,sym("OBJLST"),0);
            if (mode&4) wr_long(&c,sym("OFREE"),0);
            if (mode&8) wr_long(&c,sym("FREE"),0);
            wr_word(&c,sym("GAMSTATE"),mode&16 ? eq::game::INPREGAME2 : 0);
            wr_word(&c,sym("reduce_bog"),flags&1);
            auto child=rd_long(&c,sym("FREE"));
            c.r[A5]=images; c.r[A7]=map; c.r[A8]=bits; c.r[A9]=0xfff90005;
            c.r[A10]=palettes; c.r[A13]=parent; c.r[SP]=eq::sys::STCKST;
            current=&log[m==&b];
            if ((m==&b && !register_background_blocks(sym,error)) ||
                !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"background sprite error")) {
                std::fprintf(stderr,"%s\n",error.c_str()); return 2;
            }
            const auto entry=sym("bgnd_addblk");
            if (!call(&c,entry)) {
                std::fprintf(stderr,"addblk fault at %08x z %u mode %u flags %u\n",c.fault_pc,z,mode,flags);
                return m==&a ? 2 : 1;
            }
            if (m==&b && !gsp_native_find(entry)->calls) return 2;
            if (m==&a) {
                if (bool(c.c)!=bool(mode&4)) return 2;
                if (!(mode&4)) {
                    if (rd_long(&c,sym(z<80 ? "BAKLST" : "OBJLST"))!=obj ||
                        rd_long(&c,obj+D::OIMG)!=image || gsp_rd(&c,bits,8)!=0xb5) return 2;
                    if (z<80) ++back; else ++front;
                    children+=child && rd_long(&c,parent)==child;
                }
            }
        }
        if (!machine_comparison::same(a,b) || log[0]!=log[1]) {
            std::fprintf(stderr,"background sprite z %u mode %u flags %u ST %08x/%08x reports %zu/%zu\n",
                         z,mode,flags,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),log[0].size(),log[1].size()); return 1;
        }
        ++cases; reports+=unsigned(log[0].size());
    }
    std::printf("%u block creations matched, %u background and %u foreground sprites, %u children, %u errors\n",
                cases,back,front,children,reports);
    return back && front && children && reports ? 0 : 2;
}

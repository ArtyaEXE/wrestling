#include "../machine_compare.h"
#include "game/background.h"
#include "xlat/eq.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
namespace B=eq::bakgnd_asm;
namespace D=eq::display;
uint32_t xy(int x,int y) { return (uint32_t(y)<<16)|uint16_t(x); }
}

int check_blocks()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    const auto baseline=a.ram;
    unsigned searches=0, hits=0, lists=0, clipped=0;
    for (unsigned n : {0u,1u,5u,6u,7u,16u,31u,64u}) for (int query=-18; query<=58; ++query)
        for (unsigned variant=0;variant<2;++variant) {
            for (auto *m : {&a,&b}) {
                m->ram=baseline; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *k){return m->symbol(k);};
                gsp_set_st(&c,variant ? 0xf0000030 : 0x30);
                for (unsigned i=0;i<32;++i) c.r[i]=0x81132800+i;
                const auto table=sym("SPRCSTR");
                uint32_t first=0;
                for (unsigned i=0;i<=n;++i) {
                    const int x=int(i/(variant ? 3 : 1))*2-13;
                    const auto block=table+B::BLOCK_SIZE*i;
                    wr_word(&c,block+B::MAP_X,x);
                    if (!first && x>=query) first=block;
                }
                c.r[A0]=query; c.r[A1]=table; c.r[A2]=table+B::BLOCK_SIZE*n; c.r[SP]=eq::sys::STCKST;
                if (m==&b && !register_background_blocks(sym,error)) return 2;
                const auto entry=sym("bgnd_get1stx");
                if (!call(&c,entry)) return m==&a ? 2 : 1;
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a) { if (c.r[A0]!=first) return 2; hits+=first!=0; }
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"background search n %u query %d variant %u flags %08x/%08x\n",n,query,variant,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
            }
            ++searches;
        }
    constexpr int coords[][2]={{-25,30},{-26,30},{50,30},{51,30},{2,-17},{2,-18},{2,40},{2,41},
                               {-20,-10},{-21,-11},{50,40},{51,41},{1,2},{0x7fff,0x7fff}};
    for (unsigned length=0;length<=5;++length) for (unsigned start=0;start<14;++start)
        for (unsigned variant=0;variant<4;++variant) {
            for (auto *m : {&a,&b}) {
                m->ram=baseline; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *k){return m->symbol(k);};
                gsp_set_st(&c,variant&1 ? 0xf0000030 : 0x30);
                for (unsigned i=0;i<32;++i) c.r[i]=0x91375300+i;
                const auto objects=sym("OBJSTR"), head=sym("BAKLST"), flags=sym("BAKBITS"), images=sym("SPRCSTR");
                wr_long(&c,head,length ? objects : 0);
                wr_long(&c,sym("OFREE"),objects+8*D::OBSIZ);
                for (unsigned i=0;i<length;++i) {
                    const auto obj=objects+i*D::OBSIZ, img=images+i*64;
                    const auto &point=coords[(start+i*(variant&2 ? 3 : 1))%14];
                    wr_word(&c,obj+D::OXPOS,point[0]); wr_word(&c,obj+D::OYPOS,point[1]);
                    wr_long(&c,obj+D::OIMG,img); wr_word(&c,img+B::MAP_W,5); wr_word(&c,img+B::MAP_H,7);
                    wr_long(&c,obj+D::OPLINK,flags+i*8); gsp_wr(&c,flags+i*8,8,0x80|i|0x60);
                    wr_long(&c,obj,i+1==length ? 0 : obj+D::OBSIZ);
                }
                c.r[A3]=xy(-20,-10); c.r[A4]=xy(50,40); c.r[A8]=head; c.r[SP]=eq::sys::STCKST;
                if (m==&b && !register_background_blocks(sym,error)) return 2;
                const auto entry=sym("bgnd_delnonvis");
                if (!call(&c,entry)) return m==&a ? 2 : 1;
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a) for (unsigned i=0;i<length;++i) clipped+=(gsp_rd(&c,flags+i*8,8)&0x80)==0;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"background clip length %u start %u variant %u flags %08x/%08x\n",length,start,
                             variant,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
            }
            ++lists;
        }
    std::printf("%u map searches matched, %u found, %u background lists matched with %u removals\n",searches,hits,lists,clipped);
    return hits && clipped ? 0 : 2;
}

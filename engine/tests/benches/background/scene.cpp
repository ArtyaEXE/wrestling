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
using Log = std::vector<std::array<uint32_t,2>>;
Log *errors;
int diagnostic(gsp_t *c) { errors->push_back({c->r[A1],c->r[A2]}); return 0; }
uint32_t xy(int x,int y) { return (uint32_t(y)<<16)|uint16_t(x); }
struct Camera { int x,y; };
constexpr Camera views[]={{0,0},{16,8},{100,50},{-60,-20},{-300,0},{300,0},{0,0}};
}

int check_scene()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto initial=a.ram;
    unsigned cases=0,added=0,reports=0,scrolls=0;
    for (unsigned stage=0;stage<3;++stage) for (unsigned mode=0;mode<96;++mode) {
        for (auto *m : {&a,&b}) {
            m->ram=initial; game_ram_bytes=m->ram.data();
            auto &c=m->cpu; auto sym=[&](const char *s){return m->symbol(s);};
            const auto base=sym("SPRCSTR"), desc=base+512, table=base+1536, images=base+5120;
            gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
            wr_long(&c,sym("BAKMODS"),base);
            wr_long(&c,sym("BAKLST"),0); wr_long(&c,sym("OBJLST"),0);
            if (mode&4) wr_long(&c,sym("OFREE"),0);
            wr_long(&c,sym("SCRNTL"),xy(0,0)); wr_long(&c,sym("SCRNLR"),xy(60,40));
            // Each descriptor has its own position and shares the sorted block and image tables.
            const unsigned modules=(mode/8)%4, count=mode%7==3 ? 0 : 14;
            const int offsets[][2]={{0,0},{-190,-34},{60,40}};
            for (unsigned i=0;i<modules;++i) {
                const auto header=desc+i*192;
                wr_long(&c,base+i*64,header);
                wr_long(&c,base+i*64+32,xy(offsets[i][0]+int(mode%3),offsets[i][1]));
                // Exercise a module ending exactly at the top edge and one pixel above it.
                const int height = i==1 && (mode&16) ? 34-int(mode&1) : 96;
                wr_long(&c,header,xy(192,height)); wr_word(&c,header+32,count);
                wr_long(&c,header+48,table); wr_long(&c,header+80,images); wr_long(&c,header+112,base+6656);
            }
            wr_long(&c,base+modules*64,0); wr_long(&c,base+6656,sym("RUBYPAL"));
            const int xs[]={-251,-250,-249,-65,-5,-1,0,0,12,36,59,60,61,124,290};
            const int ys[]={-10,-1,0,32,39,40,41};
            for (unsigned i=0;i<15;++i) {
                const auto block=table+i*B::BLOCK_SIZE, img=images+i*80;
                wr_word(&c,block,(i==9 ? 100 : 5)<<8);
                wr_word(&c,block+B::MAP_X,xs[i]);
                wr_word(&c,block+B::MAP_Y,ys[(mode+i)%7]);
                wr_word(&c,block+B::MAP_HDR,i);
                wr_long(&c,img,xy(i<3 ? 250 : 4+(i%3),i%4 ? 8 : 1));
                wr_long(&c,img+32,0x12340000+i); wr_word(&c,img+B::MAP_CTRL,0);
            }
            for (unsigned i=0;i<64;i+=8)
                gsp_wr(&c,sym("BAKBITS")+i,8,mode&2 ? 0x49 : 0);
        }
        unsigned tick=0;
        for (auto view : views) {
            Log logs[2];
            for (auto *m : {&a,&b}) {
                auto &c=m->cpu; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto sym=[&](const char *s){return m->symbol(s);};
                const auto base=sym("SPRCSTR"),table=base+1536;
                gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
                for (unsigned i=0;i<32;++i) c.r[i]=0x81386200+i;
                c.r[SP]=eq::sys::STCKST; c.r[A13]=rd_long(&c,sym("ACTIVE"));
                wr_long(&c,sym("WORLDTL"),xy(view.x,view.y));
                c.r[A3]=xy(view.x,view.y); c.r[A4]=xy(view.x+60,view.y+40);
                c.r[A7]=sym("BAKBITS"); c.r[A0]=base;
                if (stage==0) {
                    c.r[A1]=table; c.r[A2]=table+(mode%7==3 ? 0 : 14)*B::BLOCK_SIZE;
                    c.r[A5]=base+5120; c.r[A9]=0; c.r[A10]=base+6656;
                }
                errors=&logs[m==&b];
                if ((m==&b && !register_background_scene(sym,error)) ||
                    !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"map scan allocation error")) return 2;
                const char *entries[]={"bgnd_addmod","bgnd_scanmod","BGND_UD1"};
                const auto entry=sym(entries[stage]), before=rd_long(&c,sym("OFREE"));
                if (!call(&c,entry)) {
                    std::fprintf(stderr,"scene fault %08x stage %u mode %u tick %u\n",c.fault_pc,stage,mode,tick);
                    return m==&a ? 2 : 1;
                }
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a && before!=rd_long(&c,sym("OFREE"))) ++added;
            }
            if (!machine_comparison::same(a,b) || logs[0]!=logs[1]) {
                std::fprintf(stderr,"scene stage %u mode %u tick %u ST %08x/%08x logs %zu/%zu\n",
                             stage,mode,tick,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size()); return 1;
            }
            reports+=unsigned(logs[0].size()); ++cases; ++tick;
            if (stage==2 && tick>1) ++scrolls;
        }
    }
    std::printf("%u map updates matched, %u object pool changes, %u consecutive scrolls, %u allocation errors\n",
                cases,added,scrolls,reports);
    return added && reports && scrolls ? 0 : 2;
}

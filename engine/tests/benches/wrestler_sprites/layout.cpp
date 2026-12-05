#include "../machine_compare.h"
#include "game/wrestler_sprites.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace P=eq::plyr;
namespace D=eq::display;
namespace I=eq::sys;
using Errors=std::vector<std::array<uint32_t,4>>;
Errors *observed;
int diagnostic(gsp_t *c) {
    observed->push_back({c->r[A1],c->r[A2],c->r[SP],rd_long(c,c->r[SP]+128)});
    return 0;
}
void image(gsp_t *c,uint32_t header,unsigned seed) {
    wr_long(c,header,0x00120011+seed); wr_long(c,header+I::ISAG,0x21340012+seed);
    wr_word(c,header+I::ICTRL,0xb8d5+seed);
    wr_word(c,header+I::IANIOFFX,0xfff3+seed); wr_word(c,header+I::IANIOFFY,7+seed);
}
}

int check_layout()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    const auto initial=a.ram;
    unsigned cases=0,shadows=0,multipart=0,accessories=0,traps=0;
    for (unsigned mode=0;mode<96;++mode) for (unsigned phase=0;phase<18;++phase) {
        Errors logs[2];
        for (auto *m : {&a,&b}) {
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
            gsp_set_st(&c,phase&1 ? 0xf0000030 : 0x30);
            for (unsigned i=0;i<32;++i) c.r[i]=0x81730200+i;
            c.r[SP]=eq::sys::STCKST;
            wr_word(&c,sym("PCNT"),phase);
            const auto palette=sym("RUBYPAL");
            if (mode&16) for (unsigned i=0;i<I::NUMPALT;++i) wr_word(&c,sym("PALTRAM")+i*I::PALTSIZ,4+i);
            if (mode&32) wr_long(&c,sym("PALRAM")+8*I::PALRSIZ,palette);
            const auto mask=phase==0 ? 0u : phase==1 ? 127u : (1u<<(phase%7)) | (phase&1 ? 1u<<((phase+3)%7) : 0u);
            for (unsigned i=0;i<eq::game::NUM_WRES;++i) {
                const auto w=sym("SPRCSTR")+i*eq::mproc::SPRCSIZ, table=w+0xa00;
                const auto primary=w+0xc20, secondary=w+0xe20, held=w+0x1020;
                const auto obj=sym("OBJSTR")+8*i*D::OBSIZ, attached=obj+6*D::OBSIZ;
                wr_long(&c,sym("process_ptrs")+i*32,mask & (1u<<i) ? w : 0);
                for (unsigned j=0;j<6;++j) {
                    wr_long(&c,table+j*32,obj+j*D::OBSIZ);
                    wr_word(&c,obj+j*D::OBSIZ+D::OCTRL,0x7e51-j);
                }
                wr_long(&c,w+P::OBJ_BASE,table);
                wr_long(&c,w+P::OBJ_XPOS,0xff423216u+0x11570*i);
                constexpr uint32_t levels[]={0,0x05abffff,0x05ac0000,0x05ac0001,0x07a33456,0xf878d654};
                wr_long(&c,w+P::OBJ_ZPOS,levels[(phase+i)%6]);
                wr_word(&c,w+P::INRING,mode&1); wr_word(&c,w+P::GROUND_Y,int(i)-7);
                wr_word(&c,w+P::OBJ_YPOSINT,phase-8); wr_word(&c,w+P::OBJ_CONST,0x2a37+i);
                wr_word(&c,w+P::OBJ_CONTROL,(mode&2 ? D::M_FLIPH : 0)|0xa026);
                wr_word(&c,w+P::OBJ_PAL,(i+3)*0x101);
                wr_word(&c,w+P::ANIMODE,(mode&4 ? 1u<<eq::anim::MODE_NOSHADOW_BIT : 0)|
                        (mode&8 ? 1u<<eq::anim::MODE_INVISIBLE_BIT : 0));
                wr_word(&c,w+P::PLYR_SHADOW,0x7891);
                const auto n=1+(phase+i)%3, mcount=1+(phase+i)%2;
                auto make_frame=[&](uint32_t frame,unsigned count) {
                    wr_word(&c,frame+I::IPCOUNT,count);
                    image(&c,frame,5+i);
                    for (unsigned j=1;j<count;++j) image(&c,frame+I::IANI2Y+j*(I::ICBZ-I::IANI2Y),10*i+j);
                };
                make_frame(primary,n); make_frame(secondary,mcount);
                wr_long(&c,primary+I::IANI2X,phase&1 ? 0x0003fff9 : 0xffffffff);
                wr_long(&c,w+P::CUR_FRAME,primary); wr_long(&c,w+P::CUR_FRAME2,secondary);
                wr_word(&c,w+P::ANIMODE2,0x2b58);
                image(&c,held,11+i); wr_long(&c,held+I::ICMAP,palette);
                wr_long(&c,w+P::ATTIMG_IMG,attached); wr_long(&c,attached+D::OIMG,held);
                wr_word(&c,attached+D::OFLAGS,0xa357); wr_word(&c,attached+D::OCTRL,0xc7d6);
                wr_long(&c,w+P::ATTIMG_CUR_FRAME,phase%3==0 ? 0 : held);
                wr_long(&c,w+P::ATTIMG_LAST_FRAME,phase%3==1 ? held : 0);
                wr_word(&c,w+P::ATTACHIMG_XOFF,i-5); wr_word(&c,w+P::ATTACHIMG_YOFF,4+i);
                wr_word(&c,w+P::ATTACHIMG_ZOFF,phase-9);
            }
            observed=&logs[m==&b];
            const auto entry=sym("set_images");
            if ((m==&b && !register_wrestler_sprites(sym,error)) ||
                !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"attachment palette trap")) return 2;
            if (!call(&c,entry)) { std::fprintf(stderr,"layout fault %08x mode %u phase %u\n",c.fault_pc,mode,phase); return m==&a ? 2 : 1; }
            if (m==&b && !gsp_native_find(entry)->calls) return 2;
            if (m==&a) for (unsigned i=0;i<eq::game::NUM_WRES;++i) if (mask & (1u<<i)) {
                const auto w=sym("SPRCSTR")+i*eq::mproc::SPRCSIZ, obj=sym("OBJSTR")+i*8*D::OBSIZ;
                if (rd_long(&c,obj+D::OIMG)!=sym("shadow")) return 2;
                ++shadows;
                multipart+=!(mode&8) && rd_long(&c,obj+2*D::OBSIZ+D::OIMG)!=0;
                accessories+=phase%3!=0 && rd_long(&c,w+P::ATTIMG_LAST_FRAME)==w+0x1020;
            }
        }
        if (!machine_comparison::same(a,b) || logs[0]!=logs[1]) {
            std::fprintf(stderr,"layout mode %u phase %u flags %08x/%08x traps %zu/%zu\n",mode,phase,
                         gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size());
            if (!logs[0].empty() && !logs[1].empty()) for (unsigned j=0;j<4;++j)
                std::fprintf(stderr,"diag[%u] %08x/%08x\n",j,logs[0][j],logs[1][j]);
            return 1;
        }
        ++cases; traps+=unsigned(logs[0].size());
    }
    std::printf("%u wrestler layouts matched with %u shadows, %u multipart bodies, %u attachments, %u palette traps\n",
                cases,shadows,multipart,accessories,traps);
    return multipart && accessories && traps ? 0 : 2;
}

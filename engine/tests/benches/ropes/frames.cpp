#include "../machine_compare.h"
#include "game/rope_task.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace R=eq::ropes_asm;
namespace D=eq::display;
using Log=std::vector<std::array<uint32_t,2>>;
Log *recorded;
int diagnostic(gsp_t *c) { recorded->push_back({c->r[A1],c->r[A2]}); return returns(c); }
}

int check_frames()
{
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error)) return 2;
    const auto initial=a.ram;
    unsigned cases=0,direct_cases=0,reports=0,sprites=0,ends=0,redirects=0;
    for (unsigned stage=0;stage<2;++stage) for (unsigned mode=0;mode<128;++mode) for (unsigned phase=0;phase<8;++phase) {
        Log logs[2];
        const bool uses_default_callback = stage && !(mode & 32);
        for (auto *m : {&a,&b,&direct}) {
            if (m==&direct && !uses_default_callback) continue;
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto &c=m->cpu; auto sym=[&](const char *s){return m->symbol(s);};
            gsp_set_st(&c,mode&1 ? 0xf0000030u : 0x30u);
            for (unsigned i=0;i<32;++i) c.r[i]=0x81730500+i;
            const auto data=sym("SPRCSTR"), sequence=data+512, script=data+1024, pair=data+1536;
            const auto upper=sym("OBJSTR"), lower=upper+D::OBSIZ, top=sym("SUPER_9"), bottom=sym("HITCOMBO2");
            const auto first=mode&2 ? (phase&1 ? eq::sys::ROM-1 : 0) : top;
            const auto second=mode&4 ? 0 : bottom;
            wr_long(&c,data,phase==1 && stage ? 0 : upper); wr_long(&c,data+R::PD_OBJ2,lower);
            wr_long(&c,data+R::PD_SQPTR,sequence); wr_long(&c,data+R::PD_SCPTR,script);
            wr_word(&c,data+R::PD_SQCNT,phase==0 ? 0 : phase==2 ? 2 : 1);
            wr_word(&c,data+R::PD_SQCNT+16,0x7612); wr_word(&c,data+R::PD_SCCNT,mode&8 ? 2 : 1);
            wr_word(&c,upper+D::OID,mode&16 ? 1u<<eq::game::SUBHORZ_BIT : 3);
            wr_word(&c,lower+D::OCTRL,0xad6f); wr_word(&c,upper+D::OCTRL,0x4a91);
            wr_long(&c,pair,first); wr_long(&c,pair+32,second);
            const auto images=mode&16 ? first : pair;
            wr_word(&c,sequence,phase<4 ? 9 : phase==4 ? 0xffff : 0);
            wr_long(&c,sequence+16,phase==4 ? sequence+128 : images);
            wr_word(&c,sequence+128,3); wr_long(&c,sequence+144,images);
            wr_long(&c,script+16,sequence+128);
            wr_word(&c,script+48,phase==5 ? 0 : phase==6 ? 2 : 0xffff);
            wr_long(&c,script+64,phase==7 ? script+48 : sequence+128);
            wr_word(&c,script+96,4); wr_long(&c,script+112,sequence+128);
            c.r[A5]=data; c.r[A8]=upper; c.r[A1]=mode&32 ? sym("__blk66#x") : sym("fastanic");
            c.r[A0]=phase==7 && !(mode&2) ? eq::sys::ROM : first; c.r[A10]=c.r[A14]=kGspBack;
            c.r[SP]=eq::sys::STCKST;
            for (unsigned i=0;i<5;++i) wr_long(&c,c.r[SP]+i*32,0x137b1200+13*i+phase);
            if (!stage && (mode&64)) { c.fs[1]=16; c.fe[1]=mode&8 ? 1 : 0; }
            if (!stage && (mode&32)) { c.fs[0]=8; c.fe[0]=0; }
            if (m==&direct) {
                c.r[A8]=tick_rope_track(&c,data,upper);
                continue;
            }
            recorded=&logs[m==&b];
            if ((m==&b && !register_rope_animation(sym,error)) ||
                !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"rope image diagnostic")) return 2;
            const auto entry=sym(stage ? "rope_update" : "fastanic");
            if (!gsp_run_until(&c,entry,kGspBack)) {
                std::fprintf(stderr,"rope fault %08x stage %u mode %u phase %u\n",c.fault_pc,stage,mode,phase);
                return m==&a ? 2 : 1;
            }
            if (m==&b && !gsp_native_find(entry)->calls) return 2;
            if (m==&a && stage) {
                sprites+=rd_long(&c,upper+D::OIMG)==top;
                ends+=!rd_long(&c,data+R::PD_SQCNT);
                redirects+=rd_long(&c,data+R::PD_SCPTR)==script+96;
            }
        }
        if (!machine_comparison::same(a,b) || logs[0]!=logs[1]) {
            std::fprintf(stderr,"rope stage %u mode %u phase %u flags %08x/%08x diagnostics %zu/%zu\n",
                         stage,mode,phase,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size()); return 1;
        }
        if (!stage && logs[0].size()!=unsigned(bool(mode&2))) return 2;
        if (uses_default_callback) {
            constexpr uint32_t saved = (1u << A8) | (1u << SP);
            if (!machine_comparison::same(a,direct,256,~saved,0)) {
                std::fprintf(stderr,"direct rope track mode %u phase %u\n",mode,phase); return 1;
            }
            ++direct_cases;
        }
        ++cases; reports+=unsigned(logs[0].size());
    }
    std::printf("%u rope image and sequence calls and %u direct tracks matched, %u top images, %u script ends, %u script jumps, %u diagnostics\n",
                cases,direct_cases,sprites,ends,redirects,reports);
    return sprites && ends && redirects && reports ? 0 : 2;
}

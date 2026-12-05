#include "../machine_compare.h"
#include "game/ropes.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
namespace P=eq::mproc;
namespace R=eq::ropes_asm;
namespace G=eq::game;
}

int check_commands()
{
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error)) return 2;
    const auto initial=a.ram;
    unsigned cases=0,transfers=0,high=0,restored=0,missing=0;
    for (unsigned bank=0;bank<4;++bank) for (unsigned action=0;action<G::ROPE_COMMANDS;++action)
        for (unsigned region=0;region<12;++region) for (unsigned variant=0;variant<(action==G::ROPE_BOUNCEUD ? 4u : 6u);++variant)
            for (unsigned mode=0;mode<2;++mode) {
                for (auto *m : {&a,&b,&direct}) {
                    m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
                    auto &c=m->cpu; auto sym=[&](const char *s){return m->symbol(s);};
                    gsp_set_st(&c,mode ? 0xf0000030 : 0x30);
                    for (unsigned i=0;i<32;++i) c.r[i]=0x81648000+i;
                    const auto slot=sym("SPRCSTR")+(bank+1)*P::SPRCSIZ;
                    wr_long(&c,sym("front_rproc")+32*bank,mode ? slot : 0);
                    wr_long(&c,slot+P::PDATA,0x12345678);
                    wr_word(&c,slot+P::PROCID,0x4972+action);
                    for (auto field : {P::PA8,P::PA9,P::PA10,P::PA11}) wr_long(&c,slot+field,field*393);
                    c.r[A0]=bank; c.r[A1]=action; c.r[A2]=variant;
                    const auto bound=rd_long(&c,sym("__blk73#sspring")+(region/3)*7*32);
                    c.r[A3]=bound+(region%3)-1;
                    c.r[SP]=eq::sys::STCKST; c.r[A12]=slot+P::SPRCSIZ-256;
                    if (m==&direct) {
                        const Symbols symbols{sym,error};
                        bind_rope_commands(symbols);
                        if (!error.empty() || !apply_rope_command(&c,{bank,action,variant,c.r[A3]})) return 1;
                        continue;
                    }
                    if (m==&b && !register_rope_commands(sym,error)) return 2;
                    const auto entry=sym("rope_command");
                    if (!call(&c,entry)) return m==&a ? 2 : 1;
                    if (m==&b && !gsp_native_find(entry)->calls) return 2;
                    if (m==&a) {
                        if (rd_long(&c,slot+P::PDATA)!=0x12345678) ++transfers;
                        else ++missing;
                    }
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr,"rope bank %u command %u region %u variant %u mode %u flags %08x/%08x\n",
                                 bank,action,region,variant,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
                }
                // The game's explicit entry carries forward the saved task state and the caller's routine locals.
                const uint32_t command_scratch = (1u << A5) | (1u << A14) | (1u << B0);
                if (!machine_comparison::same(a,direct,256,command_scratch,0x0fffffffu)) {
                    std::fprintf(stderr,"direct rope bank %u command %u region %u variant %u mode %u\n",
                                 bank,action,region,variant,mode); return 1;
                }
                ++cases;
            }
    for (unsigned i=0;i<3;++i) for (unsigned mode=0;mode<8;++mode) for (unsigned z : {0u,1u,0x8000u,0xfffeu}) {
        for (auto *m : {&a,&b,&direct}) {
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto &c=m->cpu; auto sym=[&](const char *s){return m->symbol(s);};
            gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
            for (unsigned reg=0;reg<32;++reg) c.r[reg]=0x81930000+reg;
            const auto proc=sym("SPRCSTR"), objects=sym("OBJSTR"),lower=objects+eq::display::OBSIZ;
            const auto data=proc+R::PDBLKSTART+i*R::PDBLKSIZ;
            c.r[A0]=proc; c.r[A1]=i; c.r[A2]=mode&2 ? G::RZ_HIGH : 1; c.r[SP]=eq::sys::STCKST;
            wr_long(&c,data,objects); wr_long(&c,data+R::PD_OBJ2,lower);
            wr_word(&c,objects+eq::display::OZPOS,z); wr_word(&c,lower+eq::display::OZPOS,0x9977);
            if (mode&4) c.r[A4]=0;
            if (m==&direct) {
                apply_rope_depth(&c,proc,i,c.r[A2]);
                continue;
            }
            if (m==&b && !register_rope_commands(sym,error)) return 2;
            const auto entry=sym("set_rope_z");
            if (!call(&c,entry)) return m==&a ? 2 : 1;
            if (m==&b && !gsp_native_find(entry)->calls) return 2;
            if (m==&a) {
                const auto value=gsp_rd(&c,lower+eq::display::OZPOS,16);
                if (value!=(mode&2 ? 0x15a9u : z)) return 2;
                if (mode&2) ++high; else ++restored;
            }
        }
        if (!machine_comparison::same(a,b)) {
            std::fprintf(stderr,"rope depth %u mode %u z %u\n",i,mode,z); return 1;
        }
        const uint32_t depth_scratch = (1u << A0) | (1u << A1) | (1u << A3) | (1u << A14);
        if (!machine_comparison::same(a,direct,256,depth_scratch,0x0fffffffu)) {
            std::fprintf(stderr,"direct rope depth %u mode %u z %u\n",i,mode,z); return 1;
        }
        ++cases;
    }
    std::printf("%u original, reference and direct rope cases matched, %u transfers, %u ignored, %u high and %u normal depths\n",
                cases,transfers,missing,high,restored);
    return transfers && missing && high && restored ? 0 : 2;
}

#include "../machine_compare.h"
#include "core.h"
#include "game/cmos.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>

namespace {
int check_time_slices()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    unsigned cases=0;
    for (auto name : {"SET_PAGE","DEF_PAGE","RC_BYTE","RC_BYTEI","RC_WORD","RC_WORDI","RC_LONG","RC_LONGI",
                      "WC_BYTE","WC_BYTEI","WC_WORD","WC_WORDI","WC_LONG","WC_LONGI"}) {
        const auto entry=original.symbol(name), done=original.symbol("DUMRETS");
        for (int budget=1;;++budget) {
            for (auto *m : {&original,&port}) {
                auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
                gsp_native_clear(); game_ram_bytes=m->ram.data();
                gsp_set_st(&c,0x30);
                std::fill(m->ram.begin(),m->ram.end(),0);
                for (unsigned i=0;i<32;++i) c.r[i]=0x81372900+i;
                c.r[SP]=eq::sys::STCKST; c.r[A7]=machine::kCmosBase; c.r[A0]=0x98a63c12;
                for (unsigned i=0;i<4;++i) gsp_wr(&c,c.r[A7]+16*i,16,0x8920+i);
                if (m==&port && (!register_cmos_access(sym,error) || !register_cabinet_credits(sym,error))) return 2;
                c.pc=entry; gsp_push(&c,done); gsp_run(&c,budget);
                if (c.stop) return m==&original ? 2 : 1;
            }
            if (original.cpu.pc!=port.cpu.pc || original.cpu.budget!=port.cpu.budget ||
                !machine_comparison::same(original,port) || original.cmos!=port.cmos) {
                std::fprintf(stderr,"%s slice %d PC %08x/%08x budget %d/%d\n",name,budget,
                             original.cpu.pc,port.cpu.pc,original.cpu.budget,port.cpu.budget);
                return 1;
            }
            ++cases;
            if (original.cpu.pc==done && original.cpu.budget==0) {
                if (!gsp_native_find(entry)->calls) return 1;
                break;
            }
            if (budget>1024) return 2;
        }
    }
    std::printf("%u power-on CMOS instruction budgets matched the original stopping point\n",cases);
    return 0;
}
}

int check_power_on()
{
    const int result=check_time_slices();
    if (result) return result;
    std::array<uint64_t,8> original{};
    for (bool cpp : {false,true}) {
        wwf::CoreConfig cfg;
        cfg.gen_dir = "../../xlat/gen";
        cfg.prog_dir = "../../xlat";
        cfg.img_dir = WWF_BENCH_IMAGES;
        cfg.skip_selftest = cfg.free_play = false;
        cfg.natives = cpp;
        wwf::Core core;
        std::string error;
        if (!core.init(cfg,error)) { std::fprintf(stderr,"%s\n",error.c_str()); return 2; }
        for (unsigned frame = 0; frame < original.size(); ++frame) {
            if (!core.step({})) return cpp ? 1 : 2;
            const auto hash = core.game_hash();
            if (!cpp) original[frame] = hash;
            else if (hash != original[frame]) {
                std::fprintf(stderr,"power-on frame %u game hash %016llx/%016llx\n",frame,
                             static_cast<unsigned long long>(original[frame]),static_cast<unsigned long long>(hash));
                return 1;
            }
        }
    }
    std::puts("CMOS initialization and the first eight frames of the video RAM test matched");
    return 0;
}

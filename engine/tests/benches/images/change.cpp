#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace wwf::game { bool register_images(const SymbolLookup &, std::string &); }
namespace {
using namespace wwf;
using namespace game;
using Error = std::array<uint32_t,2>;
std::vector<Error> *observed;
int log_error(gsp_t *c) { observed->push_back({c->r[A1],c->r[A2]}); return 0; }
}

int check_change()
{
    machine::Machine original,native;
    std::string error;
    if (!original.init("../../xlat",error) || !native.init("../../xlat",error)) return 2;
    unsigned cases=0, diagnostics=0;
    for (uint32_t image : {0u,eq::sys::ROM-1,eq::sys::ROM,original.symbol("WGSF20_9"),original.symbol("MTCHPLT")})
        for (uint32_t control : {0u,1u,0x403fu,0xa55au,0xffffffffu}) for (unsigned flags=0; flags<(image<eq::sys::ROM ? 8u : 16u); ++flags) {
            std::vector<Error> logs[2];
            for (auto *m : {&original,&native}) {
                auto &c=m->cpu;
                gsp_native_clear(); game_ram_bytes=m->ram.data();
                auto sym=[&](const char *name){return m->symbol(name);};
                gsp_set_st(&c,(flags&1 ? 0xf0000000u : 0) | (flags&2 ? 0x28 : 0x30) | (flags&8 ? 16u<<6 : 0));
                for (unsigned i=0; i<32; ++i) c.r[i]=0x40002000+i;
                c.r[SP]=eq::sys::STCKST;
                c.r[A2]=flags%3==0 ? 0u : flags%3==1 ? 0x80000000u : 7u;
                c.r[A0]=image; c.r[A1]=control; c.r[A8]=sym("OBJSTR");
                for (unsigned i=0; i<eq::display::OBSIZ; i+=32) wr_long(&c,c.r[A8]+i,0xafffa100u+i);
                if (m==&native && !register_images(sym,error)) return 2;
                observed=&logs[m==&native];
                if (!gsp_native_register(sym("ERRORLOG"),1,log_error,"image error")) return 2;
                const auto caller=sym(flags&4 ? "DO_ROUNDS" : "announce_match");
                gsp_push(&c,caller);
                if (!gsp_run_until(&c,sym("change_image"),caller)) {
                    std::fprintf(stderr,"image call %08x pc %08x %s\n",image,c.pc,c.fault ? c.fault : "stopped"); return m==&original ? 2 : 1;
                }
                if (m==&native && !gsp_native_find(sym("change_image"))->calls) return 2;
                if (m==&original && (image<eq::sys::ROM ? logs[0]!=std::vector<Error>{{caller,2}} : !logs[0].empty())) {
                    std::fprintf(stderr,"original image %08x expected caller %08x: %zu events, first %08x/%u\n",
                                 image,caller,logs[0].size(),logs[0].empty()?0:logs[0][0][0],logs[0].empty()?0:logs[0][0][1]); return 2;
                }
            }
            if (!machine_comparison::same(original,native) || logs[0]!=logs[1] || original.cmos!=native.cmos) {
                std::fprintf(stderr,"image %08x control %08x flags %u ST %08x/%08x logs %zu/%zu\n",image,control,flags,
                             gsp_get_st(&original.cpu),gsp_get_st(&native.cpu),logs[0].size(),logs[1].size());
                return 1;
            }
            diagnostics+=unsigned(logs[0].size()); ++cases;
        }
    std::printf("%u sprite image changes and %u error callers matched\n",cases,diagnostics);
    return 0;
}

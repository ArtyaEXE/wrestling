#include "../machine_compare.h"
#include "game/high_scores.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
}

int check_pages()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    struct Page { const char *entry; unsigned audit; };
    const Page pages[]{
        {"print_inter",eq::audit::AUD_INTER},
        {"print_beaten",eq::audit::AUD_BEATEN},
        {"print_tag",eq::audit::AUD_TAG},
        {"print_hscores",eq::audit::AUD_PINSPEED},
        {"print_winstreaks",eq::audit::AUD_WINSTREAK}
    };
    for (const auto &page : pages) for (unsigned start : {0u,1u,4u}) for (auto highlight : {0u,1u,8u,18u,~0u}) {
        for (auto *m : {&a,&b}) {
            if (!m->load_state("ladder.state")) return 2;
            gsp_native_clear();
            game_ram_bytes=m->ram.data();
            auto &c=m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            auto sym=[&](const char *n){return m->symbol(n);};
            if (!call(&c,sym("clear_objs"))) return 2;
            if (highlight != ~0u) {
                wr_word(&c,sym("BAD_AUD"),0);
                if (!call(&c,sym("STORE_AUDIT"),{{A0,page.audit},{A1,highlight}}) ||
                    !call(&c,sym("GET_AUD"),{{A0,page.audit}}) || c.r[A1]!=highlight) return 2;
            }
            c.r[A12] = c.r[SP] - 0x1400;
            wr_long(&c,c.r[A12],kGspBack);
            c.r[A5]=start;
            if (m==&b && !register_high_scores(sym,error)) return 2;
            if (!gsp_run_until(&c,sym(page.entry),kGspBack)) return m==&a ? 2 : 1;
            if (!rd_long(&c,sym("OBJLST"))) return m==&a ? 2 : 1;
            if (m==&b && (!gsp_native_find(sym(page.entry)) || !gsp_native_find(sym(page.entry))->calls)) return 2;
        }
        if (!machine_comparison::same(a,b) || a.cmos!=b.cmos || a.fb!=b.fb || a.sysctrl!=b.sysctrl ||
            !std::equal(a.dma,a.dma+16,b.dma)) {
            std::fprintf(stderr,"%s start %u audit %u ST %08x/%08x\n",
                         page.entry,start,highlight,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
            return 1;
        }
    }
    return 0;
}

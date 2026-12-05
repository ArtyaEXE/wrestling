#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_crowd_animation(const SymbolLookup &, std::string &);
bool register_pin_prompt(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
uint32_t resume;
int pause(gsp_t *c) { resume = gsp_pop(c); c->pc = kGspBack; return 1; }
int end(gsp_t *c) { resume = 0; c->pc = kGspBack; return 1; }
}

int check_flash()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (unsigned control : {0u, eq::display::M_FLIPH, 0x8045u}) {
        for (auto *m : {&a,&b}) {
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes = m->ram.data();
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A9] = m->symbol("pin_objects");
            c.r[A12] = c.r[SP] - 0x2000;
            c.r[A13] = m->symbol("PRCSTR");
            const auto sprite = rd_long(&c, m->symbol("OBJLST"));
            if (!sprite) return 2;
            wr_long(&c, c.r[A9] + 32, sprite);
            wr_word(&c, sprite + eq::display::OCTRL, control);
        }
        auto entry = a.symbol("__blk325#flash_pin_txt");
        unsigned tick = 0;
        for (; entry && tick < 500; ++tick) {
            uint32_t expected = 0;
            for (auto *m : {&a,&b}) {
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *name){ return m->symbol(name); };
                if ((m == &b && (!register_pin_prompt(sym,error) || !register_crowd_animation(sym,error))) ||
                    !gsp_native_register(sym("PRCSLP"),1,pause,"pause") ||
                    !gsp_native_register(sym("SUCIDE"),1,end,"end")) return 2;
                if (!gsp_run_until(&m->cpu, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &a) expected = resume;
                else if (expected != resume || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"pin flash control %x tick %u status %08x/%08x\n",control,tick,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            entry = expected;
        }
        if (entry || tick < 5) return 2;
    }
    return 0;
}

#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game { bool register_match_title(const SymbolLookup &, std::string &); }
namespace {
using namespace wwf;
using namespace game;
uint32_t resume;
int pause(gsp_t *c) { resume = gsp_pop(c); c->pc = kGspBack; return 1; }
int done(gsp_t *c) { resume = 0; c->pc = kGspBack; return 1; }
}

int check_title_color()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned steps = 0;
    for (unsigned length : {0u,1u,4u}) for (unsigned mask : {0u,1u,5u,15u}) {
        for (auto *m : {&a,&b}) {
            if (!m->load_state("ladder.state")) return 2;
            auto &c = m->cpu;
            game_ram_bytes = m->ram.data(); c.st_rest &= ~GSP_ST_IE;
            const auto list = m->symbol("ram_lst");
            for (unsigned i = 0; i < length; ++i) {
                const auto sprite = c.r[SP] - 0x6000 + 0x400 * i;
                wr_long(&c,list + 32*i,sprite);
                wr_word(&c,sprite + eq::display::OID,eq::game::TYPTEXT | (mask & (1u<<i) ? eq::game::SUBMES1 : eq::game::SUBMES1+1));
                wr_word(&c,sprite + eq::display::OPAL,0x45a + i);
            }
            wr_long(&c,list + 32*length,0);
        }
        auto entry = a.symbol("blink_font");
        unsigned phases = 0;
        do {
            uint32_t expected = 0;
            for (auto *m : {&a,&b}) {
                gsp_native_clear(); game_ram_bytes = m->ram.data();
                auto sym = [&](const char *n){return m->symbol(n);};
                if ((m == &b && !register_match_title(sym,error)) ||
                    !gsp_native_register(sym("PRCSLP"),1,pause,"sleep") ||
                    !gsp_native_register(sym("SUCIDE"),1,done,"die")) return 2;
                if (!gsp_run_until(&m->cpu,entry,kGspBack)) return m == &a ? 2 : 1;
                if (m == &a) expected = resume;
                else if (expected != resume || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"title list length %u mask %u phase %u ST %08x/%08x\n",length,mask,phases,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            ++phases; entry = expected;
        } while (entry && phases < 48);
        if (entry || phases != 42) return 2;
        steps += phases;
    }
    std::printf("%u match title color process boundaries matched\n",steps);
    return 0;
}

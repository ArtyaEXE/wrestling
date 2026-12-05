#include "../machine_compare.h"
#include "xlat/eq.h"
#include <vector>

namespace wwf::game { bool register_crowd_animation(const SymbolLookup &, std::string &); }
namespace {
using namespace wwf;
using namespace game;
uint32_t resume;
int pause(gsp_t *c) { resume = gsp_pop(c); c->pc = kGspBack; return 1; }
int done(gsp_t *c) { resume = 0; c->pc = kGspBack; return 1; }
}

int check_combo_flash()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned steps = 0, writes = 0;
    for (bool sound : {false,true}) for (unsigned control : {0u,0x10u,0xffefu,0xffffu}) {
        std::vector<int> ports[2];
        for (auto *m : {&a,&b}) {
            if (!m->load_state("ladder.state")) return 2;
            auto &c = m->cpu;
            game_ram_bytes = m->ram.data();
            c.st_rest &= ~GSP_ST_IE;
            c.r[A12] = c.r[SP] - 0x2000;
            c.r[A13] = m->symbol("PRCSTR");
            c.r[A8] = rd_long(&c, m->symbol("OBJLST"));
            if (!c.r[A8]) return 2;
            wr_word(&c,c.r[A8] + eq::display::OCTRL,control);
            wr_word(&c,m->symbol("SOUNDSUP"),0);
            m->user = &ports[m == &b];
            m->sound_byte = [](void *user, int data){static_cast<std::vector<int> *>(user)->push_back(data);};
        }
        auto entry = a.symbol(sound ? "DO_COMBO_SOUND" : "FLASH_COMBO");
        unsigned pauses = 0;
        while (entry && pauses < 2 && steps < 1000) {
            uint32_t expected = 0;
            for (auto *m : {&a,&b}) {
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *name){return m->symbol(name);};
                if ((m == &b && !register_crowd_animation(sym,error)) ||
                    !gsp_native_register(sym("PRCSLP"),1,pause,"sleep") ||
                    !gsp_native_register(sym("SUCIDE"),1,done,"die")) return 2;
                if (!gsp_run_until(&m->cpu, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &a) expected = resume;
                else if (resume != expected || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
            }
            if (ports[0] != ports[1] || !machine_comparison::same(a,b)) {
                std::fprintf(stderr,"combo sound %d control %x step %u wake %08x ST %08x/%08x\n",sound,control,
                             steps,expected,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            if (expected == a.symbol("LIFEBAR::DO_COMBO_FLASH_AGAIN.wake")) ++pauses;
            entry = expected;
            ++steps;
        }
        if (sound ? entry != 0 || ports[0].empty() : pauses != 2) return 2;
        writes += unsigned(ports[0].size());
    }
    std::printf("%u combo animation and sound process boundaries, %u sound writes matched\n",steps,writes);
    return 0;
}

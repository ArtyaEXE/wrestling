#include "../machine_compare.h"
#include "../match_sound_tables.h"
#include "xlat/eq.h"
#include <vector>

namespace wwf::game {
bool register_announcer_queue(const SymbolLookup &, std::string &);
}

int check_crowd_response()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::mproc;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    if (!sound_bench::erase_match_sound_tables(b)) return 2;
    unsigned runs = 0, created = 0, commands = 0;
    for (auto table : {"SETUP_TABLE", "CRESCENDO_TABLE", "ROPES_CHEER", "CROWD_FAIL",
                       "CROWD_SPECIAL", "CROWD_CHEER", "CROWD_THROWN", "CROWD_ORDINARY"})
        for (unsigned setup = 0; setup < 8; ++setup) for (unsigned seed = 0; seed < 6; ++seed) {
            std::vector<int> ports[2];
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state")) return 2;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                auto sym = [&](const char *n){return m->symbol(n);};
                const auto parent = sym("PRCSTR"), child = parent + P::PRCSIZ;
                gsp_set_st(&c, 0x30);
                c.r[SP] = eq::sys::STCKST - (setup & 4) * 32;
                c.r[A13] = parent;
                c.r[A12] = parent + P::PRCSIZ - 32;
                c.r[A3] = sym(table);
                m->hcount_seed = seed * 0x41c64e6du;
                wr_long(&c, sym("RAND"), (seed + 1) * 0x23456789u);
                wr_long(&c, sym("ACTIVE"), parent);
                wr_long(&c, parent, 0);
                wr_long(&c, sym("FREE"), setup & 2 ? 0 : child);
                wr_long(&c, child, 0);
                wr_word(&c, sym("crowd_dummy_exists"), setup & 1);
                m->user = &ports[m == &b];
                m->sound_byte = [](void *u,int value) { static_cast<std::vector<int> *>(u)->push_back(value); };
                if (m == &b && !register_announcer_queue(sym,error)) return 2;
                const auto entry = sym("DO_CROWD_ANYWAY");
                if (!call(&c,entry)) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
                if (m == &a && rd_long(&c, parent) == child && rd_long(&c, child + P::PWAKE) == sym("CROWD_DUMMY")) ++created;
            }
            if (!machine_comparison::same(a,b) || a.cmos != b.cmos || ports[0] != ports[1]) {
                std::fprintf(stderr,"%s setup %u seed %u sound writes %zu/%zu ST %08x/%08x\n",
                             table,setup,seed,ports[0].size(),ports[1].size(),gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            ++runs;
            commands += unsigned(ports[0].size());
        }
    std::printf("%u crowd responses matched with %u marker processes and %u sound-board writes\n",runs,created,commands);
    return created && commands ? 0 : 2;
}

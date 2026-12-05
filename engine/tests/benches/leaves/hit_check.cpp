#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_hits(const SymbolLookup &, std::string &);
}

int check_hit_check()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (unsigned mode : {0u, 1u, 0x10u, 0x18u, 0x8000u, 0xffffu})
        for (unsigned status : {0x30u, 0xf0000030u, 0x10u, 0xf0000010u}) {
            for (auto *m : {&a, &b}) {
                auto sym = [&](const char *n) { return m->symbol(n); };
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                gsp_set_st(&c, status);
                c.r[SP] = eq::sys::STCKST;
                c.r[A10] = sym("SPRCSTR");
                c.r[A13] = c.r[A10] + eq::mproc::SPRCSIZ;
                wr_word(&c, c.r[A10] + eq::plyr::ANIMODE, mode);
                if (m == &b && !register_hits(sym,error)) return 2;
                const auto entry = sym("wres_collis_off");
                if (!call(&c, entry)) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
            }
            if (!machine_comparison::same(a,b)) return 1;
        }
    std::puts("24 hit-check masks matched registers, flags and wrestler data");
    return 0;
}

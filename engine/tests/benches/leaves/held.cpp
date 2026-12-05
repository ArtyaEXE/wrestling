#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

int check_held()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (const char *name : {"get_all_buttons_cur2", "get_all_buttons_cur", "get_all_sticks_cur"})
        for (unsigned status : {0u,1u,2u,3u,0xfffcu,0xffffu}) for (bool carry : {false,true})
            for (unsigned bit = 0; bit < 34; ++bit) {
                // Individual active bits in either player's packed switch bank, plus all-up and all-down.
                const unsigned switches = bit < 32 ? 1u << bit : bit == 32 ? 0 : ~0u;
                for (auto *m : {&a, &b}) {
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *n){ return m->symbol(n); };
                    auto &c = m->cpu;
                    gsp_set_st(&c, 0x30);
                    c.c = carry;
                    c.n = c.v = 1;
                    for (int r = 0; r < 32; ++r) c.r[r] = 0x1234abcd + r;
                    c.r[SP] = eq::sys::STCKST;
                    wr_word(&c, sym("PSTATUS"), status);
                    wr_long(&c, sym("switches_cur"), switches);
                    wr_long(&c, sym("switches_cur") + 32, ~switches);
                    if (m == &b && !register_wrestle_leaves(sym, error)) return 2;
                    const auto entry = sym(name);
                    if (!call(&c, entry)) return m == &a ? 2 : 1;
                    if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr, "%s PSTATUS %04x raw %08x carry %d flags %08x/%08x\n",
                                 name, status, switches, carry, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
            }
    return 0;
}

#include "../machine_compare.h"
#include "game/game.h"
#include "xlat/eq.h"

// The ring's vertical line lookups (get_rope_x, calc_line_x) against the translated routines: the side rope chosen at
// and beside the centre, each built table row, and both ends of the table. Every register and the flags are compared.
namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

int check_ring_lines()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;

    // The line tables as the original builds them; both machines start each case from this same work RAM.
    std::fill(original.ram.begin(), original.ram.end(), 0);
    gsp_set_st(&original.cpu, 0x30);
    original.cpu.r[SP] = eq::sys::STCKST;
    gsp_native_clear();
    game_ram_bytes = original.ram.data();
    if (!call(&original.cpu, original.symbol("set_up_line_tables"))) return 2;
    const auto tables = original.ram;
    const auto object = original.symbol("OBJSTR");

    unsigned cases = 0;
    for (const char *entry : {"get_rope_x", "calc_line_x"})
        for (const char *table : {"vln_right_rope", "vln_left_rope"})
            for (uint32_t x : {0u, 1u, 0x100u, 0x431u, 0x432u, 0x433u, 0x500u, 0x7FFFu, 0x8000u, 0xFFFFu})
                for (uint32_t z : {0u, 1u, 2u, 0x20u, 0x40u, 0x80u, 0xC0u, 0x100u, 0x200u, 0x3FFu, 0x7FFFu, 0x8000u}) {
                    for (auto *m : {&original, &port}) {
                        m->ram = tables;
                        game_ram_bytes = m->ram.data();
                        gsp_native_clear();
                        auto &c = m->cpu;
                        auto sym = [&](const char *name) { return m->symbol(name); };
                        for (auto &r : c.r) r = 0;
                        gsp_set_st(&c, 0x30);
                        c.r[SP] = eq::sys::STCKST;
                        c.r[A13] = object;
                        c.r[A6] = sym(table);
                        wr_word(&c, object + P::OBJ_XPOSINT, x);
                        wr_word(&c, object + P::OBJ_ZPOSINT, z);
                        if (m == &port && !register_wrestle_leaves(sym, error)) {
                            std::fprintf(stderr, "%s\n", error.c_str());
                            return 2;
                        }
                        const auto entry_address = sym(entry);
                        if (!entry_address || !call(&c, entry_address)) return m == &port ? 1 : 2;
                        if (m == &port && !gsp_native_find(entry_address)->calls) return 2;
                    }
                    if (!machine_comparison::same(original, port)) {
                        std::fprintf(stderr, "%s %s X=%04x Z=%04x: ST %08x/%08x\n", entry, table, x, z,
                                     gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
                        return 1;
                    }
                    ++cases;
                }
    std::printf("%u ring-line lookups matched (both ropes, the centre X, every table row and both ends)\n", cases);
    return 0;
}

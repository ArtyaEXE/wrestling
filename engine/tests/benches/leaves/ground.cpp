#include "../machine_compare.h"
#include "game/game.h"
#include "xlat/eq.h"

// calc_ground_y against the translated routine: the ring level, the two mat edges, the climbing-through and the
// pregame state decide the floor, the in-ring word and the priority. Every register and the final flags are compared.
namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

int check_ground()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;

    std::fill(original.ram.begin(), original.ram.end(), 0);
    gsp_set_st(&original.cpu, 0x30);
    original.cpu.r[SP] = eq::sys::STCKST;
    gsp_native_clear();
    game_ram_bytes = original.ram.data();
    if (!call(&original.cpu, original.symbol("set_up_line_tables"))) return 2;
    const auto tables = original.ram;
    const auto fighter = original.symbol("SPRCSTR");
    const auto gamestate = original.symbol("GAMSTATE");

    unsigned cases = 0;
    for (uint32_t ring : {0u, 1u, 5u, 0xFFFFu})
        for (uint32_t z : {0u, 0x5BCu, 0x5BDu, 0x5BEu, 0x100u, 0x400u, 0x800u, 0x8000u, 0xFFFFu})
            for (uint32_t x : {0u, 1u, 0x100u, 0x200u, 0x300u, 0x3FFu, 0x400u, 0x420u, 0x430u, 0x440u, 0x500u,
                               0x7FFFu, 0x8000u, 0xFFFFu})
                for (uint32_t climbing : {0u, 1u, 0x8000u})
                    for (uint32_t state : {9u, 0u, 0xFFFFu}) {
                        for (auto *m : {&original, &port}) {
                            m->ram = tables;
                            game_ram_bytes = m->ram.data();
                            gsp_native_clear();
                            auto &c = m->cpu;
                            auto sym = [&](const char *name) { return m->symbol(name); };
                            for (auto &r : c.r) r = 0;
                            gsp_set_st(&c, 0x30);
                            c.r[SP] = eq::sys::STCKST;
                            c.r[A13] = fighter;
                            wr_word(&c, fighter + P::INRING, ring);
                            wr_word(&c, fighter + P::OBJ_ZPOSINT, z);
                            wr_word(&c, fighter + P::OBJ_XPOSINT, x);
                            wr_word(&c, fighter + P::CLIMBING_THRU, climbing);
                            wr_word(&c, gamestate, state);
                            if (m == &port && !register_wrestle_leaves(sym, error)) {
                                std::fprintf(stderr, "%s\n", error.c_str());
                                return 2;
                            }
                            const auto entry = sym("calc_ground_y");
                            if (!entry || !call(&c, entry)) return m == &port ? 1 : 2;
                            if (m == &port && !gsp_native_find(entry)->calls) return 2;
                        }
                        if (!machine_comparison::same(original, port)) {
                            std::fprintf(stderr,
                                         "calc_ground_y ring %04x z %04x x %04x climbing %04x state %04x: "
                                         "ST %08x/%08x\n", ring, z, x, climbing, state, gsp_get_st(&original.cpu),
                                         gsp_get_st(&port.cpu));
                            return 1;
                        }
                        ++cases;
                    }
    std::printf("%u calc_ground_y cases matched (ring, both mat edges, climbing through, pregame state, both floors)\n",
                cases);
    return 0;
}

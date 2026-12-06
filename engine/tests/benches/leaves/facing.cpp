#include "../machine_compare.h"
#include "game/game.h"
#include "xlat/eq.h"

// The facing leaves against the translated routines: is_a14_behind (the side bit from the X difference, the facing bit
// and the carry) and set_wrestler_xflip (the flip bit and the Z of the control word). Both sides of the argument, the
// equal X, and the sign-extended word boundaries are compared with every register and flag.
namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

int check_facing()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace G = eq::game;
    namespace D = eq::display;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto blank = original.ram;
    const auto self = original.symbol("SPRCSTR");
    const auto other = self + eq::mproc::SPRCSIZ;
    unsigned cases = 0;

    for (const char *entry : {"is_a14_behind", "set_wrestler_xflip"})
        for (uint32_t x_self : {0u, 1u, 0x100u, 0x431u, 0x432u, 0x433u, 0x7FFFu, 0x8000u, 0xFFFFu})
            for (uint32_t x_other : {0u, 1u, 0x431u, 0x432u, 0x433u, 0x7FFFu, 0x8000u, 0xFFFFu})
                for (uint32_t facing : {0u, G::MOVE_LEFT_BIT, 0x4u, G::MOVE_RIGHT_BIT, 0xCu, 0xFFFFu})
                    for (uint32_t control : {0u, D::M_FLIPH, 0x20u, D::M_FLIPH | 0x20u, 0xFFFFFFFFu}) {
                        for (auto *m : {&original, &port}) {
                            m->ram = blank;
                            game_ram_bytes = m->ram.data();
                            gsp_native_clear();
                            auto &c = m->cpu;
                            auto sym = [&](const char *name) { return m->symbol(name); };
                            for (auto &r : c.r) r = 0;
                            gsp_set_st(&c, 0x30);
                            c.r[SP] = eq::sys::STCKST;
                            c.r[A13] = self;
                            c.r[A14] = other;
                            c.r[A0] = self;
                            c.r[A1] = 0x1234;
                            wr_word(&c, self + P::OBJ_XPOSINT, x_self);
                            wr_word(&c, other + P::OBJ_XPOSINT, x_other);
                            wr_word(&c, self + P::FACING_DIR, facing);
                            wr_word(&c, other + P::FACING_DIR, facing);
                            wr_word(&c, self + P::OBJ_CONTROL, control);
                            wr_word(&c, other + P::OBJ_CONTROL, control);
                            if (m == &port && !register_wrestle_leaves(sym, error)) {
                                std::fprintf(stderr, "%s\n", error.c_str());
                                return 2;
                            }
                            const auto entry_address = sym(entry);
                            if (!entry_address || !call(&c, entry_address)) return m == &port ? 1 : 2;
                            if (m == &port && !gsp_native_find(entry_address)->calls) return 2;
                        }
                        if (!machine_comparison::same(original, port)) {
                            std::fprintf(stderr, "%s self X=%04x other X=%04x facing=%04x control=%08x: ST %08x/%08x\n",
                                         entry, x_self, x_other, facing, control, gsp_get_st(&original.cpu),
                                         gsp_get_st(&port.cpu));
                            return 1;
                        }
                        ++cases;
                    }
    std::printf("%u facing cases matched (left, right, equal X; both facing bits; flip set and clear)\n", cases);
    return 0;
}

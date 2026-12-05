#include "../machine_compare.h"
#include "game/objects.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

int check_palette()
{
    using namespace wwf;
    using namespace game;
    namespace D = eq::display;
    machine::Machine m;
    std::string err;
    if (!m.init("../../xlat", err)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    const auto first = sym("OBJSTR"), image = first + 5 * D::OBSIZ;
    const auto colors = first + 6 * D::OBSIZ, palettes = sym("PALFRAM");
    auto &c = m.cpu;
    const auto blank = c;
    std::array<std::vector<uint8_t>, 4> expected;
    const std::array<unsigned, 4> ids = {0, 0, 1, 2};
    for (bool cpp : {false, true}) {
        gsp_native_clear();
        if (cpp && !register_object_lists(sym, err)) return 2;
        c = blank;
        std::fill(m.ram.begin(), m.ram.end(), 0);
        if (cpp && !m.bind_object_pool(err)) return 2;
        gsp_set_st(&c, 0x30);
        c.r[SP] = eq::sys::STCKST;
        wr_long(&c, sym("OFREE"), first);
        wr_long(&c, first, first + D::OBSIZ);
        wr_long(&c, first + D::OBSIZ, first + 2 * D::OBSIZ);
        wr_long(&c, image, (16u << 16) | 12u);
        for (unsigned i = 0; i < ids.size(); ++i) {
            const auto color = colors + ids[i] * 128;
            wr_word(&c, color, 3);
            wr_long(&c, image + eq::sys::ICMAP, color);
            c.r[A2] = image;
            c.r[B0] = color;
            if (!gsp_call(&c, sym(i % 2 ? "BEGINOBJP" : "BEGINOBJ"))) return 2;
            if (rd_long(&c, palettes + ids[i] * 32) != color) return 1;
            if (i < 3 && (c.r[A8] != first + i * D::OBSIZ ||
                          rd_word(&c, c.r[A8] + D::OPAL) != ids[i] * 257u)) return 1;
            if (i == 3 && (c.r[A8] != rd_long(&c, sym("OBJLST")) || rd_long(&c, sym("OFREE")))) return 1;
            auto ram = machine_comparison::ram_image(m);
            const auto sp = (c.r[SP] - machine::kRamBase) / 8;
            std::fill(ram.begin() + sp - 128, ram.begin() + sp, 0);
            if (!cpp) expected[i] = std::move(ram);
            else if (ram != expected[i]) {
                std::fprintf(stderr, "palette state diverged after allocation %u\n", i + 1);
                return 1;
            }
        }
    }
    std::puts("Real palette allocation, shared color map, transfer queue and empty pool match after each call");
    return 0;
}

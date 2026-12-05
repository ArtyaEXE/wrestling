#include "../machine_compare.h"
#include "game/display.h"
#include "xlat/eq.h"

int check_manual()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) || !b.bind_draw_queue(error)) return 2;
    unsigned cases = 0;
    for (const char *name : {"QDMAN", "flash_red", "flash_white"})
        for (int space : {-192, 0, 32, 192, 384, 350 * 192})
            for (unsigned width : {16u, 31u, 32u})
                for (unsigned control : {0u, 1u, 0x800c0001u, 0x12345678u}) {
                    for (auto *m : {&a, &b}) {
                        gsp_native_clear();
                        game_ram_bytes = m->ram.data();
                        auto &c = m->cpu;
                        gsp_set_st(&c, control & 1 ? 0xf0000030 : 0x30);
                        c.fs[1] = width;
                        for (unsigned r = 0; r < 32; ++r) c.r[r] = 0x12340567u * (r + 1);
                        c.r[SP] = eq::sys::STCKST;
                        c.r[A5] = control;
                        auto sym = [&](const char *n) { return m->symbol(n); };
                        wr_long(&c, sym("DMAQCUR"), sym("DMAQ") + space);
                        if (m == &b && !register_display_dma(sym, error)) return 2;
                        const auto entry = sym(name);
                        if (!call(&c, entry)) return m == &a ? 2 : 1;
                        if (m == &b && !gsp_native_find(entry)->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b)) {
                        std::fprintf(stderr, "%s space %d width %u control %08x ST %08x/%08x\n",
                                     name, space, width, control, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                        return 1;
                    }
                    ++cases;
                }
    std::printf("%u manual DMA commands and full-screen flashes matched\n", cases);
    return 0;
}

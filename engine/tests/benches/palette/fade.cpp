#include "../machine_compare.h"
#include "game/palette.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
uint32_t wake;
int pause_fade(gsp_t *c) { wake = gsp_pop(c); c->pc = kGspBack; return 1; }
int exit_fade(gsp_t *c) { wake = 0; c->pc = kGspBack; return 1; }
}

int check_fade()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned runs = 0;
    for (const char *name : {"fade_up", "fade_down", "fade_up_half", "fade_down_half", "do_fade"})
        for (unsigned step : {17u, 64u, 256u}) for (unsigned variant = 0; variant < 5; ++variant) {
            auto entry = a.symbol(name);
            for (unsigned tick = 0; entry && tick < 32; ++tick) {
                uint32_t expected = 0;
                for (auto *m : {&a, &b}) {
                    auto &c = m->cpu;
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *n) { return m->symbol(n); };
                    const auto table = sym("OBJSTR"), list = table + 0x3000;
                    if (!tick) {
                        gsp_set_st(&c, 0xf0000030);
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x9022abcdu + i;
                        c.r[SP] = eq::sys::STCKST;
                        std::fill(m->ram.begin(), m->ram.end(), 0);
                        wr_word(&c, sym("IRQSKYE"), variant == 3 ? 0xd98c : 0x6da7);
                        c.r[A11] = step;
                        c.r[A10] = variant < 2 ? 0 : list;
                        wr_long(&c, sym("fade_list"), c.r[A10]);
                        wr_word(&c, sym("fade_start"), variant & 1 ? 156 : 5);
                        wr_word(&c, sym("fade_end"), variant & 1 ? 3 : 156);
                        wr_word(&c, sym("fade_inc"), step);
                        if (variant) {
                            for (unsigned i = 0; i < 3; ++i) {
                                const auto palette = table + i * 0x1000;
                                const auto count = i == 2 ? 255u : i + 1;
                                wr_long(&c, sym("PALRAM") + (i == 2 ? 79 : i) * eq::sys::PALRSIZ, palette);
                                wr_word(&c, palette, count);
                                for (unsigned j = 0; j < count; ++j)
                                    wr_word(&c, palette + (j + 1) * 16, 0x5c89 + j * 863 + i);
                            }
                            if (variant >= 2) {
                                wr_long(&c, list, table + 0x2080);
                                wr_long(&c, list + 32, table + (variant & 1 ? 0x2000 : 0));
                            }
                        }
                        if (variant == 4)
                            for (unsigned i = 0; i < eq::sys::NUMPALT; ++i)
                                wr_word(&c, sym("PALTRAM") + i * eq::sys::PALTSIZ, 1);
                    } else if (tick == 2 && variant == 3) {
                        // Palette membership and the exclusion list can change while the process sleeps.
                        wr_long(&c, list + 32, table + 0x1000);
                        wr_long(&c, sym("PALRAM"), 0);
                    }
                    if (m == &b && !register_palette_fades(sym, error)) return 2;
                    if (!gsp_native_register(sym("PRCSLP"), 1, pause_fade, "fade sleep") ||
                        !gsp_native_register(sym("SUCIDE"), 1, exit_fade, "fade exit")) return 2;
                    if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                    if (m == &a) expected = wake;
                    else if (wake != expected || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr, "%s step %u mode %u tick %u status %08x/%08x\n", name, step, variant,
                                 tick, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                entry = expected;
            }
            if (entry) return 2;
            ++runs;
        }
    std::printf("%u complete palette fades matched at each tick and process exit\n", runs);
    return 0;
}

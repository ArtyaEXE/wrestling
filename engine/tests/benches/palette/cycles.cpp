#include "../machine_compare.h"
#include "game/palette.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
uint32_t next;
int pause_cycle(gsp_t *c) { next = gsp_pop(c); c->pc = kGspBack; return 1; }
int end_cycle(gsp_t *c) { next = 0; c->pc = kGspBack; return 1; }
}

int check_cycles()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned runs = 0;
    for (bool table : {false, true}) for (bool late : {false, true}) for (unsigned colors : {1u, 3u, 9u})
        for (unsigned variant = 0; variant < 4; ++variant) {
            uint32_t wake = a.symbol(table ? "CYCLE_TABLE" : "COLCYC");
            for (unsigned tick = 0; tick < 12 && wake; ++tick) {
                uint32_t expected = 0;
                for (auto *m : {&a, &b}) {
                    auto sym = [&](const char *name) { return m->symbol(name); };
                    auto &c = m->cpu;
                    game_ram_bytes = m->ram.data();
                    gsp_native_clear();
                    const auto data = sym("OBJSTR"), pattern = data + 0x800, buffer = data + 0xc00;
                    const auto slot = sym("PALRAM") + (variant ? eq::sys::NUMPAL - 1 : 0) * eq::sys::PALRSIZ;
                    if (!tick) {
                        std::fill(m->ram.begin(), m->ram.end(), 0);
                        gsp_set_st(&c, 0xf0000030);
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x8c720000u + i * 37;
                        c.r[SP] = eq::sys::STCKST;
                        c.r[A12] = c.r[SP] - 0x1000;
                        c.r[A13] = sym("PRCSTR");
                        c.r[A8] = table ? (5u << 16) | colors : data;
                        c.r[A9] = table ? data : buffer;
                        c.r[A10] = table ? pattern : (5u << 16) | (colors + 5);
                        c.r[A11] = variant & 1 ? 1 : 7;
                        for (unsigned i = 0; i < 32; ++i) {
                            wr_word(&c, data + i * 16, 0xb043 + i * 23);
                            wr_word(&c, pattern + i * 16, 0x1f + i);
                        }
                        wr_word(&c, pattern + 3 * 16, variant & 1 ? 0x8011 : 0x1f);
                        if (!late) wr_long(&c, slot, data);
                        if (variant & 2)
                            for (unsigned i = 0; i < eq::sys::NUMPALT; ++i)
                                wr_word(&c, sym("PALTRAM") + i * eq::sys::PALTSIZ, 1);
                    }
                    if (late && tick == 3) wr_long(&c, slot, data);
                    if (table && tick == 10) wr_long(&c, slot, data + 16);
                    if (m == &b && !register_palette_cycles(sym, error)) return 2;
                    if (!gsp_native_register(sym("PRCSLP"), 1, pause_cycle, "cycle sleep") ||
                        !gsp_native_register(sym("SUCIDE"), 1, end_cycle, "cycle exit")) return 2;
                    next = 0;
                    if (!gsp_run_until(&c, wake, kGspBack)) return m == &a ? 2 : 1;
                    if (m == &a) {
                        expected = next;
                        if (bool(next) == (table && tick == 10)) return 2;
                    } else if (next != expected || !gsp_native_find(wake) || !gsp_native_find(wake)->calls) return 1;
                }
                if (!machine_comparison::same(a, b)) {
                    std::fprintf(stderr, "cycle table %d late %d colors %u mode %u tick %u status %08x/%08x\n",
                                 table, late, colors, variant, tick, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                wake = expected;
            }
            ++runs;
        }
    std::printf("%u palette cycles matched across every sleep and palette removal\n", runs);
    return 0;
}

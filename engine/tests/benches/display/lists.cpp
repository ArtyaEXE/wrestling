#include "../machine_compare.h"
#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
uint32_t xy(int x, int y) { return static_cast<uint16_t>(x) | (static_cast<uint32_t>(y) << 16); }
struct State {
    std::array<uint32_t, 32> regs;
    uint32_t flags, irq;
    std::array<uint16_t, 16> dma;
    std::vector<uint8_t> ram;
};
}

int check_lists()
{
    using namespace wwf;
    using namespace game;
    namespace D = eq::display;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    const auto first = sym("OBJSTR"), list = sym("OBJLST"), top = sym("DMAQ"), status = first + 4 * D::OBSIZ;
    const auto blank = m.cpu;
    auto &c = m.cpu;
    unsigned count = 0;
    for (const char *name : {"dma_objlst2d", "dma_background"})
        for (int x : {-40, -13, -12, -11, -1, 4, 42, 70})
            for (int y : {-18, -3, 7, 28})
                for (unsigned style = 0; style < 16; ++style)
                    for (unsigned mode = 0; mode < 3; ++mode) {
                        State expected;
                        for (bool cpp : {false, true}) {
                            c = blank;
                            std::fill(m.ram.begin(), m.ram.end(), 0x55);
                            if (cpp && !m.bind_object_pool(error)) return 2;
                            std::fill_n(m.dma, 16, 0);
                            gsp_native_clear();
                            if (cpp && !register_display_dma(sym, error)) return 2;
                            set_dma_draw(nullptr, nullptr);
                            for (unsigned i = 0; i < 32; ++i) c.r[i] = i * 0x10023;
                            c.r[SP] = eq::sys::STCKST;
                            gsp_set_st(&c, 0xe0000030u);
                            c.r[A0] = list;
                            c.r[A4] = top;
                            c.r[A13] = xy(48, 36);
                            c.r[A14] = xy(0, 0);
                            c.r[B0 + 2] = xy(56, 256);
                            c.r[B0 + 4] = xy(3, -2);
                            c.r[B0 + 5] = D::OFLAGS;
                            c.r[B0 + 11] = status;
                            c.r[B0 + 12] = eq::sys::DMAREGS;
                            c.r[B0 + 13] = mode == 1 ? 2 : UINT32_MAX;
                            c.r[B0 + 14] = top;
                            wr_word(&c, status, mode == 2 ? 0x8000 : 0);
                            wr_long(&c, list, first);
                            for (unsigned i = 0; i < 2; ++i) {
                                const auto node = first + i * D::OBSIZ;
                                wr_long(&c, node, i == 0 && mode == 2 ? node + D::OBSIZ : 0);
                                const unsigned flags = (style & 8 ? D::M_SCRNREL : 0) |
                                    (mode == 0 ? D::M_BOBJ : 0) | (i == 1 ? D::M_NODISP : 0);
                                wr_word(&c, node + D::OFLAGS, flags);
                                wr_word(&c, node + D::OXPOS, x + i);
                                wr_long(&c, node + D::OYVAL, xy(1234, y));
                                wr_long(&c, node + D::ODOFF, xy(1, -2));
                                wr_long(&c, node + D::OSCALE, xy(128, 256));
                                wr_long(&c, node + D::OCTRL, xy(0x8003u | (style & 1 ? D::M_FLIPH : 0) |
                                    (style & 2 ? D::M_FLIPV : 0) | (style & 4 ? 128 : 0) | (style & 8 ? 0x3000 : 0), 2));
                                wr_long(&c, node + D::OSIZE, xy(20, 16));
                                wr_long(&c, node + D::OSAG, 123456 + i * 4);
                                wr_long(&c, node + D::OPAL, xy(0x101, 0x2345));
                            }
                            if (!gsp_call(&c, sym(name))) return 2;
                            if (cpp && !gsp_native_find(sym(name))->calls) return 2;
                            State got{};
                            std::copy_n(c.r, 32, got.regs.begin());
                            std::copy_n(m.dma, 16, got.dma.begin());
                            got.flags = gsp_get_st(&c);
                            got.irq = c.io[0x11];
                            got.ram = machine_comparison::ram_image(m);
                            if (!cpp) expected = std::move(got);
                            else if (expected.regs != got.regs || expected.flags != got.flags || expected.irq != got.irq ||
                                     expected.dma != got.dma || expected.ram != got.ram) {
                                std::fprintf(stderr, "%s (%d,%d) style=%u mode=%u flags=%x/%x DMA=%d RAM=%d\n",
                                    name,x,y,style,mode,got.flags,expected.flags,got.dma==expected.dma,got.ram==expected.ram);
                                for (unsigned i = 0; i < 32; ++i)
                                    if (got.regs[i] != expected.regs[i])
                                        std::fprintf(stderr, "r%u got=%x want=%x\n",i,got.regs[i],expected.regs[i]);
                                return 1;
                            }
                        }
                        ++count;
                    }
    std::printf("%u background and object lists match clipping, queued words, DMA and return state\n", count);
    return 0;
}

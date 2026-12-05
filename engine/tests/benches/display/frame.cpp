#include "../machine_compare.h"
#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {
using Command = std::array<uint16_t, 12>;
struct Snapshot {
    std::vector<uint8_t> ram;
    std::array<uint32_t, 32> regs;
    std::array<uint16_t, 16> dma;
    std::array<uint32_t, 8> hardware;
    std::vector<Command> draws;
};
}

int check_frame()
{
    using namespace wwf;
    using namespace game;
    namespace D = eq::display;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    const auto initial = c;
    const auto first = sym("OBJSTR"), manual_end = sym("DMAQ") + D::BQCELL * D::NOBJ;
    std::vector<Command> draws;
    m.user = &draws;
    m.dma_draw = [](void *user, const uint16_t *words) {
        if (!(words[1] & 0x8000)) return;
        Command command;
        std::copy_n(words, command.size(), command.begin());
        static_cast<std::vector<Command> *>(user)->push_back(command);
    };
    unsigned cases = 0;
    for (const char *name : {"DISPLAY", "vel_add", "dpageflip_off"})
        for (unsigned options = 0; options < (std::string_view(name) == "DISPLAY" ? 64u : 32u); ++options)
            for (unsigned manual : {0u, 1u, 3u}) {
                Snapshot expected;
                for (bool cpp : {false, true}) {
                    gsp_native_clear();
                    if (cpp && !register_display_dma(sym, error)) return 2;
                    c = initial;
                    m.direct_video = cpp;
                    std::fill(m.ram.begin(), m.ram.end(), 0);
                    if (cpp && (!m.bind_object_pool(error) || !m.bind_draw_queue(error))) return 2;
                    std::fill_n(m.dma, 16, 0);
                    m.win_l = m.win_t = 21;
                    m.win_r = m.win_b = 67;
                    draws.clear();
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12345000u + i * 4;
                    c.r[SP] = eq::sys::STCKST;
                    gsp_set_st(&c, options & 1 ? 0xf0000030u : 0x30u);
                    wr_word(&c, sym("DISPLAYON"), options & 1);
                    wr_word(&c, sym("special_screen"), options & 2);
                    wr_word(&c, sym("dpage"), options & 4);
                    wr_word(&c, sym("HALT"), options & 8);
                    wr_long(&c, sym("WORLDTLX"), 0xfffd0022u);
                    wr_long(&c, sym("WORLDTLY"), 0x70002u);
                    wr_long(&c, sym("SCRNLR"), 0x00f00120u);
                    wr_long(&c, sym("TOP_LEFT"), 0x00020003u);
                    wr_long(&c, sym("BOT_RIGHT"), 0xfffdfffeu);
                    const char *screen = options & 2 ? "dpageflip_off" : "__blk210#novel";
                    wr_long(&c, sym("WHICH_SCREEN"), sym(options & 32 ? "DUMRETS" : screen));
                    wr_long(&c, sym("DMAQCUR"), manual_end - manual * D::BQCELL);
                    for (unsigned i = 0; i < manual * 6; ++i)
                        wr_long(&c, manual_end - (i + 1) * 32, 0x81120023u + i * 0x1023u);
                    wr_long(&c, sym("OBJLST"), options & 16 ? first : 0);
                    wr_long(&c, sym("BAKLST"), options & 16 ? first + 2 * D::OBSIZ : 0);
                    for (unsigned i = 0; i < 3; ++i) {
                        const auto node = first + i * D::OBSIZ;
                        wr_long(&c, node, !i ? node + D::OBSIZ : 0);
                        wr_long(&c, node + D::OXVEL, 0xfff10000u + i);
                        wr_long(&c, node + D::OYVEL, 0x7fff0876u + i);
                        wr_long(&c, node + D::OZVEL, 0x1234u + i);
                        wr_long(&c, node + D::OXVAL, (20u + i) << 16);
                        wr_long(&c, node + D::OYVAL, (32u + i) << 16);
                        wr_long(&c, node + D::OZVAL, 0xfffffaaau + i);
                        wr_long(&c, node + D::OSIZE, 0x160015);
                        wr_long(&c, node + D::OCTRL, 0x8003);
                    }
                    c.r[A0] = sym("OBJLST");
                    if (!gsp_call(&c, sym(name))) return 2;
                    if (cpp && !gsp_native_find(sym(name))->calls) return 2;
                    Snapshot got;
                    got.ram = machine_comparison::ram_image(m);
                    const auto sp = (eq::sys::STCKST - machine::kRamBase) / 8;
                    std::fill(got.ram.begin() + sp - 128, got.ram.begin() + sp, 0); // discarded call and interrupt frames
                    std::copy_n(c.r, 32, got.regs.begin());
                    std::copy_n(m.dma, 16, got.dma.begin());
                    got.hardware = {m.win_l, m.win_t, m.win_r, m.win_b, c.io[0x11], c.io[0x12], c.io[9], gsp_get_st(&c)};
                    got.draws = draws;
                    if (!cpp) expected = std::move(got);
                    else if (expected.ram != got.ram || expected.regs != got.regs || expected.dma != got.dma ||
                             expected.hardware != got.hardware || expected.draws != got.draws) {
                        std::fprintf(stderr,"%s options=%u manual=%u RAM=%d DMA=%d HW=%d draws=%zu/%zu\n",
                            name,options,manual,got.ram==expected.ram,got.dma==expected.dma,got.hardware==expected.hardware,
                            got.draws.size(),expected.draws.size());
                        for (unsigned i = 0; i < 32; ++i) if (got.regs[i] != expected.regs[i])
                            std::fprintf(stderr, "r%u %x/%x\n",i,got.regs[i],expected.regs[i]);
                        return 1;
                    }
                }
                ++cases;
            }
    std::printf("%u display frames, velocity updates and page resets match RAM, hardware and DMA output\n", cases);
    return 0;
}

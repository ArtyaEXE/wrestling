#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder(const native::SymbolLookup &, std::string &);
}
int check_line()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    const auto initial = c;
    unsigned count = 0, traps = 0;
    const auto line1 = sym("LINE_1");
    const int widths[] = {-32768, -1, 0, 1, 399, 400, 401, 32767};
    for (const char *entry : {"LINES", "after display", "DISPLAY_LINE", "NO_DISPLAY_LINE"})
        for (unsigned alt : {0u, 64u})
            for (uint32_t counter : {1u, 2u, 5u, 6u})
                for (unsigned width_case = 0; width_case < 8; ++width_case)
                    for (uint32_t queued : {0xffffffffu, 0u}) {
                        c = initial;
                        std::fill(m.ram.begin(), m.ram.end(), 0x51);
                        std::fill_n(m.dma, 16, 0);
                        std::fill_n(c.io, 32, 0);
                        gsp_set_st(&c, 0xf0000030u);
                        for (int r = 0; r < 32; r++)
                            c.r[r] = 0x3210000u + 0x11u * r;
                        c.r[15] = 0x01278000u;
                        c.r[4] = c.r[30] = 0x01260000u;
                        c.r[28] = machine::kDmaBase + 192;
                        c.r[27] = 0x01210000;
                        c.r[29] = queued;
                        c.r[18] = 0x12340003;
                        c.r[10] = 0x1234ffff;
                        c.r[12] = 0x80010001;
                        c.r[14] = 0xfff7ffff;
                        gsp_wr(&c, c.r[27], 16, 0);
                        const auto start_table = line1 + alt;
                        gsp_wr(&c, sym("LINE_START"), 32, start_table);
                        gsp_wr(&c, sym("which_pal"), 16, 0x8103);
                        for (unsigned i = 0; i < 6; i++) {
                            gsp_wr(&c, start_table + 64 * i, 32, 0xfffeffffu + 0x10000u * i);
                            gsp_wr(&c, start_table + 64 * i + 32, 32,
                                   (uint32_t(widths[(i + width_case) % 8]) << 16) | 0xbeefu);
                        }
                        c.r[2] = counter;
                        c.r[3] = start_table;
                        auto start = c;
                        auto ram = m.ram;
                        auto addr = strcmp(entry, "after display") == 0 ? sym("DO_NEXT_LINE") + 32 : sym(entry);
                        gsp_native_clear();
                        if (!addr || !gsp_call(&c, addr)) {
                            printf("original %s failed pc %08x\n", entry, c.pc);
                            return 1;
                        }
                        auto expected = c;
                        auto expected_ram = m.ram;
                        std::array<uint16_t, 16> dma;
                        std::copy_n(m.dma, 16, dma.begin());
                        std::fill_n(m.dma, 16, 0);
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        c = start;
                        if (!game::register_ladder(sym, error)) {
                            puts(error.c_str());
                            return 2;
                        }
                        if (!gsp_call(&c, addr) || !gsp_native_find(addr)->calls || c.pc != expected.pc ||
                            std::memcmp(c.r, expected.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&expected) ||
                            std::memcmp(c.io, expected.io, sizeof c.io) || m.ram != expected_ram ||
                            !std::equal(dma.begin(), dma.end(), m.dma)) {
                            printf("failure %s q=%08x table=%x widthcase=%x pc=%08x/%08x st=%08x/%08x ram=%d "
                                   "io=%d dma=%d\n",
                                   entry, queued, alt, width_case, c.pc, expected.pc, gsp_get_st(&c),
                                   gsp_get_st(&expected), int(m.ram == expected_ram),
                                   int(!std::memcmp(c.io, expected.io, sizeof c.io)),
                                   int(std::equal(dma.begin(), dma.end(), m.dma)));
                            for (int r = 0; r < 32; r++)
                                if (c.r[r] != expected.r[r])
                                    printf("r%d %08x vs %08x\n", r, c.r[r], expected.r[r]);
                            return 1;
                        }
                        traps += unsigned(gsp_native_find(sym("#dmaok"))->calls);
                        ++count;
                    }
    printf("%u matched cases, %u trap returns; all registers, ST, PC, RAM including stack, interrupt and DMA "
           "registers\n",
           count, traps);
    return 0;
}

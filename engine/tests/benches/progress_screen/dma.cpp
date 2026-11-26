#include "machine/machine.h"
#include "dma_irq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder(const native::SymbolLookup &, std::string &);
}
int check_dma()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    const auto initial = c;
    unsigned count = 0, traps = 0;
    for (const char *entry :
         {"dma_it_out", "DUMRETS", "BLAST_OUT_PROGRESS_TRANS"})
        for (uint32_t queued : {0xffffffffu, 0u, 3u, 0xfffffffeu, 0x7fffffffu, 0x80000000u})
            for (unsigned busy : {0u, 0x8000u})
                for (unsigned ie : {0u, GSP_ST_IE})
                    for (unsigned field : {0x30u, 0x8u}) {
                        c = initial;
                        std::fill(m.ram.begin(), m.ram.end(), 0x51);
                        std::fill_n(m.dma, 16, 0);
                        std::fill_n(c.io, 32, 0);
                        gsp_set_st(&c, 0xf0000000u | field | ie);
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
                        gsp_wr(&c, c.r[27], 16, busy);
                        const auto blocks = sym("PROG_BLOC_START");
                        gsp_wr(&c, sym("SCREEN_SHAKE"), 32, 0x00010001);
                        gsp_wr(&c, 0x01220020, 16, 0x8123);
                        for (unsigned i = 0; i < 54; i++) {
                            auto at = blocks + i * 192;
                            gsp_wr(&c, at, 32, i % 3 == 0 || i == 53 ? 0x80010001u : 0u);
                            gsp_wr(&c, at + 32, 32, i % 5 || i == 53 ? 0x100u + i : 0u);
                            gsp_wr(&c, at + 64, 32, (i % 2 ? 0x1234ffffu : 0x1234ffffu + i));
                            gsp_wr(&c, at + 96, 32, (i % 7 ? 0x00020004u : 0u));
                            gsp_wr(&c, at + 128, 32, 0x01220000u);
                        }
                        c.r[0] = 4;
                        c.r[2] = blocks + 192 * 50;
                        auto start = c;
                        auto ram = m.ram;
                        auto addr = sym(entry);
                        gsp_native_clear();
                        if (!dma_bench::watch(sym("dma_irq"))) return 2;
                        if (!addr || !gsp_call(&c, addr)) {
                            printf("original %s failed pc %08x\n", entry, c.pc);
                            return 1;
                        }
                        auto expected = c;
                        const auto original_frames = dma_bench::frames;
                        for (const auto &frame : original_frames)
                            if (frame[2] != sym("#dmaok")) return 1;
                        auto expected_ram = m.ram;
                        std::array<uint16_t, 16> dma;
                        std::copy_n(m.dma, 16, dma.begin());
                        std::fill_n(m.dma, 16, 0);
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        c = start;
                        gsp_native_clear();
                        if (!dma_bench::watch(sym("dma_irq"))) return 2;
                        if (!game::register_ladder(sym, error)) {
                            puts(error.c_str());
                            return 2;
                        }
                        if (!gsp_call(&c, addr)) return 1;
                        const bool ram_equal = dma_bench::equal_ram(m.ram, expected_ram, start.r[15], addr == sym("BLAST_OUT_PROGRESS_TRANS") ? 1 : 0);
                        if (!gsp_native_find(addr)->calls || c.pc != expected.pc ||
                            std::memcmp(c.r, expected.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&expected) ||
                            std::memcmp(c.io, expected.io, sizeof c.io) || !ram_equal ||
                            original_frames != dma_bench::frames || !std::equal(dma.begin(), dma.end(), m.dma)) {
                            printf(
                                "failure %s q=%08x busy=%x ie=%x pc=%08x/%08x st=%08x/%08x ram=%d io=%d dma=%d\n",
                                entry, queued, busy, ie, c.pc, expected.pc, gsp_get_st(&c), gsp_get_st(&expected),
                                int(ram_equal), int(!std::memcmp(c.io, expected.io, sizeof c.io)),
                                int(std::equal(dma.begin(), dma.end(), m.dma)));
                            for (int r = 0; r < 32; r++)
                                if (c.r[r] != expected.r[r])
                                    printf("r%d %08x vs %08x\n", r, c.r[r], expected.r[r]);
                            return 1;
                        }
                        traps += unsigned(original_frames.size());
                        ++count;
                    }
    printf("%u matched cases, %u trap returns; all registers, ST, PC, RAM outside discarded CALL slots, trap frames and DMA "
           "registers\n",
           count, traps);
    return traps ? 0 : 1;
}

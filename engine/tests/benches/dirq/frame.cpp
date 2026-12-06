#include "../machine_compare.h"
#include "game/dirq.h"
#include "game/display.h"
#include "game/execution.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;

struct Result {
    std::array<uint32_t, 32> regs;
    std::array<uint16_t, 32> io;
    std::array<uint16_t, 16> dma;
    std::vector<uint8_t> ram, cmos;
    std::vector<uint16_t> picture, palette;
    uint32_t pc, status, noise;
    int row;
    bool operator==(const Result &b) const {
        return regs == b.regs && io == b.io && dma == b.dma && ram == b.ram && cmos == b.cmos &&
               picture == b.picture && palette == b.palette && pc == b.pc && status == b.status && noise == b.noise && row == b.row;
    }
};
}

int check_frame()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    const auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    c.st_rest |= GSP_ST_IE;
    c.io[0x12] = GSP_INT_DI | GSP_INT_HI | GSP_INT_X1;
    for (const unsigned enabled : {GSP_INT_DI, GSP_INT_DI | GSP_INT_X1, GSP_INT_DI | GSP_INT_HI, GSP_INT_HI}) {
        c.io[0x11] = static_cast<uint16_t>(enabled);
        if (display_interrupt_ready(&c) != ((enabled & GSP_INT_DI) && !(enabled & GSP_INT_HI))) return 1;
    }
    c.io[0x11] = GSP_INT_DI;
    c.st_rest &= ~GSP_ST_IE;
    if (display_interrupt_ready(&c)) return 1;
    enum Video { drawing, unfinished_tick, queued, no_flip, page0, page1, no_erase, nested_dma, consecutive_dma, restart, wrap_tick };
    unsigned count = 0, dispatcher_restarts = 0;
    for (auto video : {drawing, unfinished_tick, queued, no_flip, page0, page1, no_erase, nested_dma, consecutive_dma, restart, wrap_tick})
        for (auto clock : {~0u, 0u, 1u, 26u})
            for (auto ticks : {0u, 7u})
                for (auto seed : {0u, 1u, 2u}) {
                    Result reference{};
                    for (int backend = 0; backend < 3; ++backend) {
                        const bool cpp = backend != 0;
                        m.cpu.palette_ram_base = 0;
                        m.cpu.frame_timing_base = 0;
                        if (!m.load_state("ladder.state")) return 2;
                        if (cpp && (!m.bind_palette_state(error) || !m.bind_frame_timing(error))) return 2;
                        m.process_frame.phase = backend == 2 ? ProcessFrame::external : ProcessFrame::disabled;
                        gsp_native_clear();
                        if (cpp && (!register_display_dma(sym, error) || !register_frame_interrupt(sym, error))) return 2;
                        m.direct_video = cpp;
                        // Keep the beam within one scanline throughout this isolated interrupt, including the queue timeout.
                        m.frame_insns = 20000000;
                        m.vcount_base = 10000000;
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x523400u + i * 29;
                        c.r[SP] = eq::sys::STCKST;
                        c.r[B0 + 13] = video == queued || video == nested_dma ? 0 : ~0u;
                        c.r[B0 + 12] = eq::sys::DMAREGS;
                        c.r[B0 + 14] = sym("DMAQ") + 0xc0;
                        m.dma_draw = nullptr;
                        if (video == consecutive_dma) {
                            // Each command immediately raises X1 again, as on the engine's blitter.
                            m.user = &c;
                            m.dma_draw = [](void *user, const uint16_t regs[12]) {
                                auto *cpu = static_cast<gsp_t *>(user);
                                cpu->io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
                                if (regs[1] & 0x8000) cpu->io[0x12] |= GSP_INT_X1;
                            };
                            c.r[B0 + 13] = 1;
                            c.r[B0 + 14] += 0xc0;
                            wr_word(&c, sym("DMAQ") + 16, 0x8000);
                            wr_word(&c, sym("DMAQ") + 0xc0 + 16, 0x8000);
                        }
                        c.io[0x11] = GSP_INT_DI | GSP_INT_X1;
                        c.io[0x12] = GSP_INT_DI | (video == nested_dma || video == consecutive_dma ? GSP_INT_X1 : 0);
                        m.coin_bits = static_cast<uint16_t>(0x020fu ^ seed);
                        m.player[0] = static_cast<uint8_t>(0x3fu ^ (seed << 4));
                        m.player[1] = 0x55;
                        m.player[2] = static_cast<uint8_t>(0xf0u ^ seed);
                        m.player[3] = 0;
                        m.dip = static_cast<uint16_t>(0x123fu ^ seed);
                        // Exercise both release and held bits in each direction of the two input banks.
                        wr_long(&c, sym("switches_cur"), seed ? 0xaaaaaaaa : 0x55555555);
                        wr_long(&c, sym("switches_cur") + 32, seed ? 0xffff00ff : 0x0000ff00);
                        wr_word(&c, sym("GAMSTATE"), 1);
                        wr_word(&c, sym("dirqdraw"), video == drawing);
                        const auto elapsed = video == restart ? 399 : video == wrap_tick ? 0xffff : video == unfinished_tick;
                        wr_word(&c, sym("dirqtimer"), elapsed);
                        wr_word(&c, sym("dirqcnt"), ticks);
                        wr_word(&c, sym("dpageflip"), video == no_flip ? 0 : video == no_erase ? 0xffff : 1);
                        wr_word(&c, sym("dpage"), video == page1 ? 0xffff : 0);
                        wr_word(&c, sym("DISPLAYON"), 0);
                        wr_word(&c, sym("IRQSKYE"), 0x4567u + seed);
                        wr_long(&c, sym("_clk_rd"), clock);
                        wr_long(&c, sym("C_FLAGS"), seed ? 0xff800153u : 0);
                        wr_long(&c, sym("COINCNTR"), seed == 1 ? 0x00000102u : seed == 2 ? 0x02010000u : 0u);
                        wr_word(&c, sym("C_FRAC"), seed ? 0x0100u + seed - 1 : 0);
                        const auto palette = sym("PALTRAM"), color = sym("PRCSTR");
                        wr_word(&c, palette, 1);
                        wr_long(&c, palette + 16, color);
                        wr_word(&c, palette + 48, 18);
                        wr_word(&c, palette + 64, 0);
                        wr_word(&c, color, 0x3456);
                        std::fill(m.fb.begin(), m.fb.end(), 0x7e3u);
                        gsp_set_st(&c, GSP_ST_IE | 0x30);
                        const auto stop = video == restart && ticks == 7 ? sym("init_prog") : kGspBack;
                        if (backend == 2) {
                            c.pc = kGspBack;
                            auto state = interrupt_state(&c);
                            const bool returned = deliver_display_tick(&c, sym("DIRQ"), state);
                            if (returned != (stop == kGspBack) || c.pc != stop || c.stop) return 2;
                        } else {
                            gsp_trap(&c, 10, kGspBack);
                        }
                        if (backend != 2 && !gsp_run_until(&c, c.pc, stop)) {
                            std::fprintf(stderr, "DIRQ video=%u clock=%x ticks=%u native=%d fault=%s pc=%x\n",
                                         video, clock, ticks, cpp, c.fault ? c.fault : "", c.pc);
                            return 2;
                        }
                        // A normal return leaves the interrupted stack where it found it: the trap's two
                        // words are popped, not kept. A restart abandons the frame (the original leaves SP
                        // in the handler's pushed registers); that case is compared with the original below.
                        if (backend != 0 && stop == kGspBack && c.r[SP] != eq::sys::STCKST) {
                            std::fprintf(stderr, "DIRQ video=%u ticks=%u backend %d left SP %x (expected %x)\n",
                                         video, ticks, backend, c.r[SP], eq::sys::STCKST);
                            return 1;
                        }
                        if (backend == 1 && stop != kGspBack) ++dispatcher_restarts;
                        Result r{};
                        std::copy_n(c.r, r.regs.size(), r.regs.begin());
                        std::copy_n(c.io, r.io.size(), r.io.begin());
                        std::copy_n(m.dma, r.dma.size(), r.dma.begin());
                        r.ram = machine_comparison::ram_image(m);
                        const auto sp = (c.r[SP] - machine::kRamBase) / 8;
                        std::fill(r.ram.begin() + sp - 768, r.ram.begin() + sp, 0);
                        r.cmos = m.cmos;
                        r.picture = m.fb;
                        r.palette = m.colram;
                        r.pc = c.pc;
                        r.status = gsp_get_st(&c);
                        r.noise = m.hcount_seed;
                        r.row = cpp ? m.screen.start_row : video::Screen::row_of(c.io[9]);
                        if (!cpp) reference = std::move(r);
                        else if (!(reference == r)) {
                            const auto d = std::mismatch(reference.ram.begin(), reference.ram.end(), r.ram.begin());
                            std::fprintf(stderr, "DIRQ video=%u clock=%x ticks=%u seed=%u regs=%d io=%d RAM=%x CMOS=%d pixels=%d colors=%d row=%d/%d flags=%x/%x\n",
                                         video, clock, ticks, seed, reference.regs == r.regs, reference.io == r.io,
                                         d.first == reference.ram.end() ? 0 : unsigned(machine::kRamBase + 8 * (d.first - reference.ram.begin())),
                                         reference.cmos == r.cmos, reference.picture == r.picture, reference.palette == r.palette,
                                         reference.row, r.row, reference.status, r.status);
                            return 1;
                        }
                    }
                    ++count;
                }
    if (!dispatcher_restarts) return 1;
    std::printf("%u display interrupts match input edges, registers, video pages, palettes, coin timers and return"
                " (%u dispatcher restarts)\n", count, dispatcher_restarts);
    return 0;
}

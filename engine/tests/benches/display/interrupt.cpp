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
using Words = std::array<uint16_t, 12>;
struct Recorder {
    machine::Machine *m;
    std::vector<Words> commands;
};
void record(void *user, const uint16_t *words)
{
    auto &r = *static_cast<Recorder *>(user);
    Words command;
    std::copy_n(words, command.size(), command.begin());
    r.commands.push_back(command);
    std::copy(command.begin(), command.end(), r.m->dma);
}
struct State {
    std::array<uint32_t, 32> registers;
    uint32_t pc, flags;
    std::vector<std::array<uint32_t, 2>> queue_states;
    std::array<uint16_t, 16> dma;
    std::vector<uint8_t> ram;
    std::vector<Words> commands;
};
}

int check_interrupt()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    const auto queue = sym("DMAQ"), entry = sym("dma_irq");
    if (!queue || !entry) return 2;
    auto &c = m.cpu;
    const auto blank = c;
    Recorder recorder{&m, {}};
    m.user = &recorder;
    m.dma_draw = record;
    unsigned count = 0;
    for (auto length : {1u, 2u, 4u})
        for (auto width : {8u, 16u, 32u})
            for (auto dest : {eq::sys::DMAREGS, queue + 6 * 32, queue + 5 * 32, queue + 3})
                for (bool callback : {false, true}) {
                    State expected;
                    for (bool cpp : {false, true}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x75);
                        std::fill_n(m.dma, 16, 0);
                        recorder.commands.clear();
                        gsp_native_clear();
                        if (cpp && !register_display_dma(sym, error)) return 2;
                        set_dma_draw(cpp && callback ? record : nullptr, &recorder);
                        for (unsigned i = 0; i < 6 * length; ++i)
                            wr_long(&c, queue + i * 32, 0x82012345u + 0x10037u * i);
                        c.r[SP] = eq::sys::STCKST;
                        c.r[B0 + 12] = dest;
                        c.r[B0 + 13] = length - 1;
                        c.r[B0 + 14] = queue + length * 6 * width;
                        c.io[0x11] = 0x206;
                        std::vector<std::array<uint32_t, 2>> queue_states;
                        for (unsigned i = 0; i < length; ++i) {
                            gsp_push(&c, kGspBack);
                            gsp_push(&c, 0xa0000030u);
                            gsp_set_st(&c, 0x30);
                            c.fs[1] = static_cast<uint8_t>(width);
                            if (!gsp_run_until(&c, entry, kGspBack)) return 2;
                            if (cpp && !gsp_native_find(entry)->calls) return 2;
                            queue_states.push_back({c.r[B0 + 13], c.io[0x11]});
                        }
                        State got{};
                        std::copy_n(c.r, 32, got.registers.begin());
                        got.pc = c.pc;
                        got.flags = gsp_get_st(&c);
                        got.queue_states = queue_states;
                        std::copy_n(m.dma, 16, got.dma.begin());
                        got.ram = m.ram;
                        got.commands = recorder.commands;
                        if (!cpp) expected = std::move(got);
                        else if (expected.registers != got.registers || expected.pc != got.pc ||
                                 expected.flags != got.flags || expected.queue_states != got.queue_states ||
                                 expected.dma != got.dma || expected.ram != got.ram || expected.commands != got.commands) {
                            std::fprintf(stderr, "DMA IRQ length=%u width=%u destination=%x callback=%d\n",
                                         length, width, dest, callback);
                            return 1;
                        }
                    }
                    ++count;
                }
    // At frame start the display IRQ may have queued more sprites. An enabled
    // higher priority IRQ must get the machine back before the first DMA command.
    c = blank;
    c.trace = nullptr; // Free play has finished the board startup trace.
    gsp_native_clear();
    if (!register_display_dma(sym, error)) return 2;
    set_dma_draw(record, &recorder);
    recorder.commands.clear();
    m.process_frame.phase = ProcessFrame::waiting;
    c.r[SP] = eq::sys::STCKST;
    c.r[B0 + 12] = eq::sys::DMAREGS;
    c.r[B0 + 13] = 1;
    c.r[B0 + 14] = queue + 2 * 192;
    for (unsigned i = 0; i < 12; ++i) wr_long(&c, queue + 32 * i, i);
    gsp_set_st(&c, GSP_ST_IE | 0x30);
    const auto status = gsp_get_st(&c), pc = c.pc;
    for (auto higher : {GSP_INT_HI, GSP_INT_DI, GSP_INT_WV}) {
        c.io[0x11] = c.io[0x12] = static_cast<uint16_t>(higher | GSP_INT_X1);
        if (drain_pending_dma(&c, pc) || !recorder.commands.empty() || c.r[B0 + 14] != queue + 384) return 1;
    }
    c.io[0x11] = c.io[0x12] = GSP_INT_X1 | GSP_INT_X2;
    if (drain_pending_dma(&c, pc) || !gsp_irq_ready(&c) || (c.io[0x11] & GSP_INT_X1) ||
        recorder.commands.size() != 2 || recorder.commands[0][0] != 6 || recorder.commands[1][0] != 0 ||
        c.r[B0 + 14] != queue || c.pc != pc || c.r[SP] != eq::sys::STCKST || gsp_get_st(&c) != status ||
        c.traps || c.frame_dispatches || c.sync_dispatches) {
        std::fprintf(stderr, "pending DMA before X2: %zu commands, enable=%04x, cursor=%08x\n",
                     recorder.commands.size(), c.io[0x11], c.r[B0 + 14]);
        return 1;
    }
    set_dma_draw(nullptr, nullptr);
    std::printf("%u DMA queues match commands in order, registers, enable bit, memory and RETI\n", count);
    return 0;
}

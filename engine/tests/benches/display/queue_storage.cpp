#include "../machine_compare.h"
#include "game/display.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace wwf::game;
using Words = std::array<uint16_t, 12>;

int check_projection(machine::Machine &reference, machine::Machine &candidate)
{
    const auto base = candidate.cpu.draw_ram_base, cursor = candidate.cpu.draw_cursor_address;
    const auto shadow = candidate.ram.begin() + (base - machine::kRamBase) / 8;
    const auto cursor_shadow = candidate.ram.begin() + (cursor - machine::kRamBase) / 8;
    std::fill_n(shadow, DrawQueue::byte_size, 0xb9);
    std::fill_n(cursor_shadow, 4, 0xb9);
    unsigned cases = 0;
    for (unsigned index = 0; index <= DrawQueue::capacity + 2; ++index) {
        auto address = base + index * DrawCommand::bits;
        if (index == DrawQueue::capacity + 1) address = cursor;
        if (index == DrawQueue::capacity + 2) address = cursor + 32;
        for (int offset : {-31, -8, -1, 0, 4, 15, 24, 65, 127, 167, 191})
            for (int width : {1, 7, 8, 16, 29, 32}) {
                const auto field = address + offset;
                const auto value = field * 0x9235fe61u + width;
                game_ram_bytes = reference.ram.data();
                gsp_wr(&reference.cpu, field, width, value);
                const auto expected = gsp_rd(&reference.cpu, field, width);
                game_ram_bytes = candidate.ram.data();
                gsp_wr(&candidate.cpu, field, width, value);
                if (gsp_rd(&candidate.cpu, field, width) != expected) {
                    std::fprintf(stderr, "Display projection differs at %08x width %d\n", field, width);
                    return 1;
                }
                ++cases;
            }
    }
    const auto poisoned = [](uint8_t byte) { return byte == 0xb9; };
    if (!std::all_of(shadow, shadow + DrawQueue::byte_size, poisoned) ||
        !std::all_of(cursor_shadow, cursor_shadow + 4, poisoned) ||
        !machine_comparison::same_ram(reference.ram, candidate)) {
        std::fputs("Display projection used the old RAM backing or lost a neighboring field\n", stderr);
        return 1;
    }
    std::printf("%u display field accesses matched across both queues, cursor and neighboring objects\n", cases);
    return 0;
}

struct Recorder {
    gsp_t *cpu;
    std::vector<Words> commands;
};
void record(void *user, const uint16_t *words)
{
    auto &recorder = *static_cast<Recorder *>(user);
    Words command;
    std::copy_n(words, command.size(), command.begin());
    recorder.commands.push_back(command);
    recorder.cpu->io[0x12] |= GSP_INT_X1;
}

int resume_queue(machine::Machine &board, const std::vector<Words> &expected, unsigned played)
{
    auto &c = board.cpu;
    board.process_frame.phase = ProcessFrame::waiting;
    c.trace = nullptr;
    gsp_native_clear();
    Recorder recorder{&c, {}};
    board.user = &recorder;
    board.dma_draw = record;
    const auto pc = c.pc;
    const auto stack = c.r[SP], status = gsp_get_st(&c);
    const auto was_pending = board.draws.pending();
    c.io[0x11] = c.io[0x12] = GSP_INT_DI | GSP_INT_X1;
    if (drain_pending_dma(&c, pc) || !recorder.commands.empty() || board.draws.pending() != was_pending)
        return 1;
    c.io[0x11] = c.io[0x12] = GSP_INT_X1;
    const bool drained = drain_pending_dma(&c, pc);
    board.user = nullptr;
    board.dma_draw = nullptr;
    if (!drained || !board.draws.active || board.draws.pending() ||
        recorder.commands != std::vector<Words>(expected.begin() + played, expected.end()) ||
        c.r[B0 + 13] != UINT32_MAX || c.r[B0 + 14] != board.cpu.draw_ram_base || (c.io[0x11] & GSP_INT_X1) ||
        c.pc != pc || c.r[SP] != stack || gsp_get_st(&c) != status ||
        c.frame_dispatches || c.sync_dispatches || c.sync_calls || c.traps) {
        std::fprintf(stderr, "Native display restore began at %u, drew %zu of %u commands\n",
                     played, recorder.commands.size(), was_pending);
        return 1;
    }
    return 0;
}
} // namespace

int check_queue_storage()
{
    using namespace wwf;
    using namespace wwf::game;
    machine::Machine reference, candidate;
    std::string error;
    if (!reference.init("../../xlat", error) || !candidate.init("../../xlat", error) ||
        !candidate.bind_object_pool(error) || !candidate.bind_draw_queue(error)) return 2;
    if (const auto fail = check_projection(reference, candidate)) return fail;

    const auto top = candidate.symbol("DMAQ");
    auto &c = candidate.cpu;
    c.r[A4] = c.r[B0 + 14] = top;
    c.r[B0 + 12] = eq::sys::DMAREGS;
    c.r[B0 + 13] = UINT32_MAX;
    c.r[SP] = eq::sys::STCKST;
    gsp_set_st(&c, GSP_ST_IE | 0x30);
    candidate.draws.active = true;
    std::vector<Words> expected;
    for (unsigned i = 0; i < DrawQueue::frame_capacity; ++i) {
        const DrawCommand command{0x80030000 + i, 3 * i, 7 * i, 13 * i, 17 * i, 23 * i};
        if (append_display_command(&c, command) != i - 1u) return 1;
        expected.push_back(command.words());
    }
    if (c.r[A4] != candidate.cpu.draw_ram_base || candidate.draws.pending() != expected.size()) return 1;

    constexpr char path[] = "draw_queue_projection.state";
    for (const auto played : {0u, 11u, DrawQueue::frame_capacity - 1}) {
        candidate.draws.next = played;
        c.r[B0 + 14] = top - played * DrawCommand::bits;
        c.r[B0 + 13] = candidate.draws.legacy_count();
        if (!candidate.save_state(path) || !reference.load_state(path) ||
            !machine_comparison::same_ram(reference.ram, candidate)) return 2;
        for (auto *source : {&reference, &candidate}) {
            machine::Machine resumed;
            if (!source->save_state(path) || !resumed.init("../../xlat", error) ||
                !resumed.bind_draw_queue(error) || !resumed.load_state(path)) return 2;
            if (const auto fail = resume_queue(resumed, expected, played)) return fail;
        }
    }
    std::remove(path);
    std::printf("All %u frame slots matched, including six active FWM3 loads and IRQ priority\n", DrawQueue::frame_capacity);
    return 0;
}

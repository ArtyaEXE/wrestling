#include "../machine_compare.h"
#include "game/dirq.h"
#include "game/screen_wipe.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace wwf::game;

int check_ram(machine::Machine &reference, machine::Machine &candidate)
{
    const auto base = candidate.cpu.frame_timing_base;
    const auto page = machine::kRamBase + GSP_DISPLAY_PAGE_BITS, rolling = base + GSP_ROLLING_FRAME_BITS;
    constexpr uint8_t poison = 0xb9;
    const auto shadow = [&](uint32_t address) { return candidate.ram.begin() + (address - machine::kRamBase) / 8; };
    std::fill_n(shadow(base), FrameTiming::bytes, poison);
    std::fill_n(shadow(page), 2, poison);
    std::fill_n(shadow(rolling), 2, poison);
    const uint32_t edges[]{page, page + 16, base, base + 16, base + 32, base + 48, base + 64,
                           base + 80, rolling, rolling + 16};
    unsigned accesses = 0;
    for (auto edge : edges) {
        for (int bit = -31; bit <= 31; ++bit) {
            const auto address = edge + bit;
            for (const int width : {1, 7, 8, 16, 27, 32}) {
                const auto value = address * 0x7260b687u + width;
                game_ram_bytes = reference.ram.data();
                gsp_wr(&reference.cpu, address, width, value);
                const auto expected = gsp_rd(&reference.cpu, address, width);
                game_ram_bytes = candidate.ram.data();
                gsp_wr(&candidate.cpu, address, width, value);
                if (gsp_rd(&candidate.cpu, address, width) != expected) {
                    std::fprintf(stderr, "Display timing projection differs at %08x width %d\n", address, width);
                    return 1;
                }
                ++accesses;
            }
        }
    }
    const auto marker = [poison](uint8_t byte) { return byte == poison; };
    if (!std::all_of(shadow(base), shadow(base) + FrameTiming::bytes, marker) ||
        !std::all_of(shadow(page), shadow(page) + 2, marker) ||
        !std::all_of(shadow(rolling), shadow(rolling) + 2, marker) ||
        !machine_comparison::same_ram(reference.ram, candidate)) return 1;
    std::printf("%u legacy fields matched across seven native timing words and their neighbors\n", accesses);
    return 0;
}

int check_wait(machine::Machine &board)
{
    auto *c = &board.cpu;
    c->trace = nullptr;
    c->running_slice = GSP_FRAME_SLICE;
    board.process_frame.phase = ProcessFrame::external;
    c->r[SP] = eq::sys::STCKST;
    const SymbolLookup sym = [&](const char *name) { return board.symbol(name); };
    std::string error;
    gsp_native_clear();
    if (!register_screen_wipe(sym, error)) return 2;
    machine::Machine snapshot;
    if (!snapshot.init("../../xlat", error)) return 2;
    game_ram_bytes = board.ram.data();
    constexpr char path[] = "held_display_timer.state";
    unsigned cases = 0;
    for (auto initial : {0u, 13u, 0x7fffu, 0x8000u, 0xffffu}) {
        for (bool signed_field : {false, true}) {
            gsp_set_st(c, signed_field ? 0x30u : 0x10u);
            c->budget = 500;
            gsp_push(c, kGspBack);
            write_frame_word(c, FrameWord::elapsed, initial);
            const auto previous = signed_field ? gsp_sext(initial, 16) : initial;
            if (!park_display_wait(c, previous) || c->pc != sym("dirqwlp") ||
                board.process_frame.display_timer != previous) {
                std::fprintf(stderr, "Could not park display wait at timer %08x\n", previous);
                return 1;
            }

            // The scheduler gets the wait value even if a service has reused A0.
            c->r[A0] = 0x39153e00;
            if (!board.save_state(path) || !snapshot.load_state(path)) return 2;
            if (snapshot.cpu.r[A0] != previous) {
                std::fprintf(stderr, "Display wait snapshot kept the live register instead of timer %08x\n", previous);
                return 1;
            }
            game_ram_bytes = board.ram.data();
            for (unsigned held = 0; held < 3; ++held) {
                board.process_frame.display_timer.reset();
                c->r[A0] = 0x39153e00 + held;
                c->budget = 500;
                resume_display_wait(c, previous);
                if (c->pc != sym("dirqwlp") || board.process_frame.display_timer != previous ||
                    c->r[A0] != previous || !c->z || c->budget != 0) {
                    std::fprintf(stderr, "Repeated display wait lost timer %08x at tick %u\n", previous, held);
                    return 1;
                }
                ++cases;
            }
            board.process_frame.display_timer.reset();
            c->budget = 500;
            write_frame_word(c, FrameWord::elapsed, initial + 1);
            resume_display_wait(c, previous);
            if (c->pc != kGspBack || c->r[SP] != eq::sys::STCKST || c->z ||
                board.process_frame.display_timer || c->sync_calls || c->frame_dispatches || c->traps) {
                std::fprintf(stderr, "Display wait failed to wake across %04x to %04x, PC=%08x SP=%08x\n",
                             initial, (initial + 1) & 0xffff, c->pc, c->r[SP]);
                return 1;
            }
        }
    }
    std::remove(path);
    std::printf("%u repeated ticks preserved the wait, with ten wakes including signed and 16-bit wrap boundaries\n", cases);
    return 0;
}
} // namespace

int check_timing()
{
    machine::Machine reference, candidate;
    std::string error;
    if (!reference.init("../../xlat", error) || !candidate.init("../../xlat", error) ||
        !candidate.bind_frame_timing(error)) return 2;
    if (const auto failed = check_ram(reference, candidate)) return failed;

    constexpr char path[] = "frame_timing_projection.state";
    for (auto *source : {&reference, &candidate}) {
        if (!source->save_state(path)) return 2;
        for (bool cpp : {false, true}) {
            machine::Machine loaded;
            if (!loaded.init("../../xlat", error) || (cpp && !loaded.bind_frame_timing(error)) ||
                !loaded.load_state(path)) return 2;
            if (!machine_comparison::same_ram(reference.ram, loaded)) {
                std::fprintf(stderr, "Display timing differs after FWM3 load, native=%d\n", cpp);
                return 1;
            }
        }
    }
    std::remove(path);
    std::puts("Four FWM3 loads preserved timing and adjacent RAM in both directions");
    return check_wait(candidate);
}

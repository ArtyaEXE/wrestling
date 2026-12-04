#include "../screen_process.h"
#include "cpu/gsp.h"
#include <fstream>
#include <string>

namespace {
using namespace screen_bench;
constexpr unsigned frames_per_case = 96;

struct Route {
    const char *entry, *wake;
    unsigned snapshot_at;
};

bool in_process_list(Process &run)
{
    for (auto slot = run.core.peek32(run.sym("ACTIVE")); slot; slot = run.core.peek32(slot))
        if (slot == run.parent) return true;
    return false;
}

bool compare_route(const Route &route, bool reference)
{
    Process run;
    if (!run.init(!reference, true) || !run.restore(route.entry)) return false;
    if (!reference) run.core.enable_sync_call_profile();
    const auto slot = run.parent;
    const auto palette_table = run.sym("PALRAM"), palette = run.core.peek32(palette_table);
    const auto buffer = run.sym("cycram"), colors = run.sym("COLTAB2"), wake = run.sym(route.wake);
    if (!palette || !buffer || !colors || !wake) return false;

    const auto name = std::string(route.entry);
    const bool fixed = name == "CYCLE_TABLE", rotating = name == "COLCYC";
    if (fixed || rotating) {
        run.core.poke32(palette_table, 0);
        run.core.poke32(slot + P::PA8, fixed ? (10u << 16) | 7u : palette);
        run.core.poke32(slot + P::PA9, fixed ? palette : buffer);
        run.core.poke32(slot + P::PA10, fixed ? colors : (2u << 16) | 5u);
        run.core.poke32(slot + P::PA11, 3);
    } else {
        run.core.poke32(buffer, palette);
        run.core.poke32(buffer + 32, 0);
        run.core.poke32(slot + P::PA10, buffer);
        run.core.poke32(slot + P::PA11, 17);
        if (name == "do_fade") {
            run.core.poke32(run.sym("fade_list"), buffer);
            run.word(run.sym("fade_start"), 192);
            run.word(run.sym("fade_end"), 64);
            run.word(run.sym("fade_inc"), 11);
        }
    }

    const auto stem = "palette_" + name;
    const auto snapshot = stem + ".state";
    std::fstream stream(stem + ".trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    if (!stream) return false;
    std::vector<Process::Tick> trace;
    auto compare = [&](unsigned frame) {
        if ((fixed || rotating) && frame == 9) run.core.poke32(palette_table, palette);
        if (fixed && frame == 76) run.core.poke32(palette_table, palette + 16);
        if (!fixed && !rotating && frame == 5) run.core.poke32(buffer, 0);
        if (!run.step({}, trace)) {
            std::fprintf(stderr, "%s frame %u: %s\n", route.entry, frame, run.core.error().c_str());
            return false;
        }
        const auto &tick = trace.back();
        if (reference) return bool(stream.write(reinterpret_cast<const char *>(tick.data()), sizeof(tick)));
        Process::Tick expected{};
        if (!stream.read(reinterpret_cast<char *>(expected.data()), sizeof(expected))) return false;
        if (expected != tick || run.core.used_virtual_cpu()) {
            const char *fields[] = {"game hash", "wake", "sleep", "A8", "A9", "A10", "A11", "process stack"};
            std::fprintf(stderr, "%s frame %u (virtual CPU used: %d)\n", route.entry, frame, run.core.used_virtual_cpu());
            for (size_t i = 0; i < tick.size(); ++i) if (expected[i] != tick[i])
                std::fprintf(stderr, "  %s: %llx != %llx\n", fields[i],
                             static_cast<unsigned long long>(expected[i]), static_cast<unsigned long long>(tick[i]));
            const auto report = run.core.native_report();
            if (const auto cpu = report.find("CPU frame dispatches"); cpu != std::string::npos)
                std::fputs(report.c_str() + cpu, stderr);
            run.core.write_sync_call_profile("palette_calls.tsv");
            return false;
        }
        return true;
    };

    for (unsigned frame = 0; frame < frames_per_case; ++frame) {
        if (!compare(frame)) return false;
        if (frame == route.snapshot_at) {
            if (!in_process_list(run) || trace.back()[1] != wake) return false;
            if (reference && !run.core.save_state(snapshot)) return false;
        }
    }
    if (in_process_list(run) != rotating) return false;
    if (reference) return true;

    if (!run.core.load_state(snapshot)) return false;
    stream.seekg(std::streamoff(route.snapshot_at + 1) * sizeof(Process::Tick));
    for (unsigned frame = route.snapshot_at + 1; frame < frames_per_case; ++frame)
        if (!compare(frame)) return false;
    return in_process_list(run) == rotating;
}
} // namespace

int main()
{
#ifdef WWF_PALETTE_REFERENCE
    constexpr bool reference = true;
#else
    constexpr bool reference = false;
#endif
    if (reference != (gsp_nmodules != 0)) return 2;
    constexpr char fade_wake[] = "PAL::__blk76.empty_pal.wake";
    const Route routes[] = {{"fade_up", fade_wake, 3}, {"fade_down", fade_wake, 3},
        {"fade_up_half", fade_wake, 3}, {"fade_down_half", fade_wake, 3}, {"do_fade", fade_wake, 3},
        {"COLCYC", "UTIL::CCYCBSLP.wake", 18}, {"CYCLE_TABLE", "UTIL::__blk45.loop.wake", 67}};
    for (const auto &route : routes) if (!compare_route(route, reference)) {
        std::fprintf(stderr, "palette process %s failed (%s)\n", route.entry, reference ? "original" : "standalone");
        return 1;
    }
    if (!reference)
        std::puts("Seven palette tasks matched from entry and after loading active original snapshots without CPU dispatch");
    return 0;
}

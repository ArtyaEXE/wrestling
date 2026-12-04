// Run the screen from the live game process of the original one-player match.
#pragma once
#include "screen_process.h"
#include "cpu/gsp.h"
#include <algorithm>

namespace match_bench
{
using namespace screen_bench;
struct ScreenCase {
    const char *entry;
    unsigned player, character, frames;
    bool rumble, world, press;
    const char *parent; // Process return stored in the original match save.
    unsigned winner = 0;
    bool last_bout = false;
    int first_time = 1500, second_time = 2100;
    std::vector<const char *> restore_wakes{};
};

inline ArcadeInput screen_input(const ScreenCase &test, unsigned frame)
{
    ArcadeInput input{};
    if (test.press && (frame % 8) < 4) input.player[test.player == 2] = BTN_PUNCH;
    return input;
}

struct ScreenSnapshot {
    std::string path;
    const char *wake;
    size_t variant;
    unsigned next_frame;
    uint32_t parent;
};

inline int compare_restored_screens(const std::vector<ScreenCase> &cases, const std::vector<ScreenSnapshot> &snapshots)
{
    std::vector<std::vector<Process::Tick>> reference(snapshots.size());
    for (bool cpp : {false, true}) {
        Process run;
        if (!run.init(cpp, true)) return 2;
        for (size_t i = 0; i < snapshots.size(); ++i) {
            const auto &snapshot = snapshots[i];
            const auto &test = cases[snapshot.variant];
            if (!run.core.load_state(snapshot.path)) return 2;
            run.parent = snapshot.parent;
            auto trace = std::vector<Process::Tick>{};
            for (unsigned frame = snapshot.next_frame; frame < test.frames; ++frame) {
                if (!run.step(screen_input(test, frame), trace)) {
                    std::fprintf(stderr, "could not resume %s from %s at frame %u: %s\n", test.entry, snapshot.wake,
                                 frame + 1, run.core.error().c_str());
                    return 1;
                }
                if (cpp && trace.back() != reference[i][frame - snapshot.next_frame]) {
                    std::fprintf(stderr, "restored %s from %s first differed at frame %u\n", test.entry, snapshot.wake, frame + 1);
                    return 1;
                }
            }
            if (!cpp) reference[i] = std::move(trace);
            else {
                if (run.core.used_virtual_cpu()) {
                    std::fprintf(stderr, "restored %s from %s used the virtual CPU\n", test.entry, snapshot.wake);
                    return 1;
                }
                std::remove(snapshot.path.c_str());
            }
        }
    }
    if (!snapshots.empty()) std::printf("%zu original screen saves restored without CPU dispatch\n", snapshots.size());
    return 0;
}

inline int compare_screens(const std::vector<ScreenCase> &cases)
{
    std::vector<std::vector<Process::Tick>> ref;
    std::vector<ScreenSnapshot> snapshots;
    std::vector<std::vector<uint32_t>> fade_durations(cases.size());
    for (bool cpp : {false, true}) {
        Process run;
        if (!run.init(cpp)) return 2;
        for (size_t i = 0; i < cases.size(); ++i) {
            const auto &test = cases[i];
            if (!run.core.load_state("match_loop.state")) return 2;
            auto sym = [&](const char *s) { return run.sym(s); };
            run.parent = run.core.peek32(sym("ACTIVE"));
            while (run.parent && run.word(run.parent + P::PROCID) != eq::game::GAME_PID)
                run.parent = run.core.peek32(run.parent);
            if (!run.parent || !sym(test.entry)) return 2;
            run.core.poke32(run.parent + P::PWAKE, sym(test.entry));
            run.word(run.parent + P::PTIME, 1);
            auto stack = run.parent + P::PRCSIZ - 128;
            run.core.poke32(run.parent + P::PSPTR, stack);
            run.core.poke32(stack, sym(test.parent ? test.parent : "SUCIDE"));
            run.core.poke32(stack + 32, sym("SUCIDE"));
            run.word(sym("PSTATUS"), test.player);
            run.word(sym("belt_type"), test.world);
            run.word(sym("royal_rumble"), test.rumble);
            run.word(sym("which_player"), test.character);
            run.word(sym("which_player") + 16, test.character);
            run.word(sym("index1"), test.character);
            run.word(sym("index2"), test.character);
            run.core.poke32(sym("MATCH_TIMERS"), test.first_time);
            run.core.poke32(sym("MATCH_TIMERS") + 32, test.second_time);
            // The final scene owns the timeline after the round has been halted.
            run.word(sym("HALT"), 1);
            if (test.parent) {
                run.word(sym("match_over"), 2);
                run.word(sym("match_winner"), test.winner);
                run.word(sym("p1winstreak"), test.winner & 1);
                run.word(sym("p2winstreak"), (test.winner >> 1) & 1);
                if (test.last_bout)
                    run.core.poke32(sym("CURRENT_LADDER"), sym("LADDER") + (eq::progress_asm::FINAL_BATTLE - 1) * 32);
            }
            auto hook = gsp_native_find(sym(test.entry));
            const auto before = hook ? hook->calls : 0;
            std::vector<Process::Tick> trace;
            std::vector<bool> captured(test.restore_wakes.size());
            for (unsigned frame = 0; frame < test.frames; ++frame) {
                if (!run.step(screen_input(test, frame), trace)) return 1;
                if (!cpp && frame + 1 < test.frames) {
                    for (size_t j = 0; j < captured.size(); ++j) {
                        if (captured[j] || trace.back()[1] != sym(test.restore_wakes[j])) continue;
                        const auto path = std::string(test.entry) + '-' + std::to_string(i) + '-' + std::to_string(j) + ".state";
                        if (!run.core.save_state(path)) return 2;
                        snapshots.push_back({path, test.restore_wakes[j], i, frame + 1, run.parent});
                        captured[j] = true;
                    }
                }
                // The audio fade can be cleared before it runs. Its initial duration survives the first display wait.
                if (frame < 3) {
                    uint32_t duration = 0;
                    for (auto p = run.core.peek32(sym("ACTIVE")); p; p = run.core.peek32(p))
                        if (run.core.peek32(p + P::PWAKE) == sym("FADE_MASTER_VOL"))
                            duration = run.core.peek32(p + P::PA8);
                    if (!cpp) fade_durations[i].push_back(duration);
                    else if (duration != fade_durations[i][frame]) {
                        std::fprintf(stderr,"%s frame %u fade duration %u/%u\n",test.entry,frame+1,fade_durations[i][frame],duration);
                        return 1;
                    }
                }
                if (cpp && trace.back() != ref[i][frame]) {
                    std::fprintf(stderr, "%s variant %zu frame %u", test.entry, i, frame + 1);
                    for (unsigned f = 0; f < trace.back().size(); ++f)
                        if (ref[i][frame][f] != trace.back()[f])
                            std::fprintf(stderr, " field %u %llx/%llx", f, (unsigned long long)ref[i][frame][f],
                                         (unsigned long long)trace.back()[f]);
                    std::fputc('\n', stderr);
                    return 1;
                }
            }
            if (!cpp) {
                for (size_t j = 0; j < captured.size(); ++j) {
                    if (captured[j]) continue;
                    std::fprintf(stderr, "original %s variant %zu did not reach %s\n", test.entry, i, test.restore_wakes[j]);
                    return 2;
                }
                ref.push_back(std::move(trace));
            } else if (!hook || hook->calls == before)
                return 2;
        }
    }
    std::printf("%zu screen paths matched\n", cases.size());
    return compare_restored_screens(cases, snapshots);
}
} // namespace match_bench

// One cold start per player/mode pair. The two executables share this input reader and result check.
#include "core.h"
#include "cpu/gsp.h"
#include "script.h"
#include "xlat/eq.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace {
// A camera flash has just entered ANIM_CROWD, with its continuation still on the original process stack.
constexpr unsigned arena_save_frame = 5224;
constexpr char arena_save[] = "roster_doink_flash.state";
constexpr char restored_probe[] = "arena flash: restored original track";

unsigned long restored_flashes(const wwf::Core &core)
{
    const auto report = core.native_report();
    const auto mark = report.find(restored_probe);
    return mark == std::string::npos ? 0 : std::strtoul(report.c_str() + mark + sizeof(restored_probe) - 1, nullptr, 10);
}

bool compare_arena_restore(wwf::Core &core, const wwf::InputScript &script, std::fstream &trace)
{
    const auto before = restored_flashes(core);
    if (!core.load_state(arena_save)) return false;
    trace.clear();
    trace.seekg(std::streamoff(arena_save_frame + 1) * sizeof(uint64_t));
    for (unsigned frame = arena_save_frame + 1; frame <= arena_save_frame + 32; ++frame) {
        wwf::ArcadeInput input{};
        script.apply(frame, input);
        uint64_t expected;
        if (!core.step(input) || core.used_virtual_cpu() ||
            !trace.read(reinterpret_cast<char *>(&expected), sizeof(expected)) || core.game_hash() != expected) {
            std::fprintf(stderr, "restored arena flash diverged at frame %u\n", frame);
            return false;
        }
    }
    if (restored_flashes(core) <= before) return false;
    std::puts("Active camera flash restored from the original match and matched for 32 frames");
    return true;
}
}

int main(int argc, char **argv)
{
    using namespace wwf;
    if (argc < 5) return 2;
    const std::string fighter = argv[1], mode = argv[3], label = fighter + "_" + mode;
    const unsigned wrestler = static_cast<unsigned>(std::stoul(argv[2]));
    const bool solo = mode == "solo", rumble = mode == "rumble";
    if (!solo && !rumble && mode != "versus") return 2;
    std::string error;
    InputScript script;
    for (int i = 4; i < argc; ++i) {
        if (!script.add(argv[i], error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
    }
    constexpr unsigned fight_input = 1350;
    script.set_monkey(271 + 17 * wrestler + (solo ? 1 : rumble ? 2 : 3), fight_input, solo ? 1 : 2);
    if (!script.set_combos(WWF_BENCH_COMBOS, fighter, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }

#ifdef WWF_ROSTER_REFERENCE
    constexpr bool reference = true;
#else
    constexpr bool reference = false;
#endif
    if (reference != (gsp_nmodules > 0)) {
        std::fprintf(stderr, "unexpected linked module count %d\n", gsp_nmodules);
        return 2;
    }
    CoreConfig cfg;
    cfg.gen_dir = "../../xlat/gen";
    cfg.prog_dir = "../../xlat";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.natives = !reference;
    Core core;
    if (!core.init(cfg, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
    const auto call_report = "roster_" + label + "_calls.tsv";
    if (!reference) core.enable_sync_call_profile();
    const char *audit = std::getenv("WWF_AUTONOMY_EVIDENCE");
    if (reference && audit) core.enable_original_block_profile();
    const auto roster = core.symbol("process_ptrs"), players = core.symbol("PSTATUS");
    const auto cooperative = core.symbol("royal_rumble"), result = core.symbol("match_winner");
    if (!roster || !players || !cooperative || !result) return 2;

    std::fstream trace("roster_" + label + ".trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    if (!trace) return 2;
    unsigned matched = 0;
    for (unsigned frame = 0; frame < 10000; ++frame) {
        ArcadeInput input{};
        script.apply(frame, input);
        if (!core.step(input)) { std::fprintf(stderr, "%s frame %u: %s\n", label.c_str(), frame, core.error().c_str()); return 1; }
        if (!reference && core.used_virtual_cpu()) {
            if (!core.write_sync_call_profile(call_report)) return 2;
            std::fprintf(stderr, "%s used the virtual CPU at frame %u (see %s)\n",
                         label.c_str(), frame, call_report.c_str());
            return 1;
        }
        const auto hash = core.game_hash();
        if (reference) {
            if (!trace.write(reinterpret_cast<const char *>(&hash), sizeof(hash))) return 2;
            if (label == "DOINK_versus" && frame == arena_save_frame && !core.save_state(arena_save)) return 2;
        } else {
            uint64_t expected = 0;
            if (!trace.read(reinterpret_cast<char *>(&expected), sizeof(expected)) || hash != expected) {
                std::fprintf(stderr, "%s first mismatch at frame %u\n", label.c_str(), frame);
                return 1;
            }
        }
        if (frame >= fight_input && core.game_state() == 4 && (core.peek32(players) & 3) == (solo ? 1u : 3u) &&
            bool(core.peek32(cooperative) & 0xffff) == rumble) {
            const auto p1 = core.peek32(roster), p2 = core.peek32(roster + 32);
            if (p1 && (core.peek32(p1 + eq::plyr::WRESTLERNUM) & 0xffff) == wrestler &&
                (solo || (p2 && (core.peek32(p2 + eq::plyr::WRESTLERNUM) & 0xffff) == eq::sound_h::W_RAZOR))) ++matched;
        }
        const unsigned winner = core.peek32(result) & 0xffff;
        if (winner) {
            if (matched < 500 || winner > 3 || (!reference && trace.peek() != std::char_traits<char>::eof())) {
                std::fprintf(stderr, "%s unexpected result %u after %u verified combat frames\n", label.c_str(), winner, matched);
                return 1;
            }
            if (!reference && !core.write_sync_call_profile(call_report)) return 2;
            if (audit) {
                if (reference) {
                    if (!core.write_original_block_profile(std::string(audit) + "/" + label + ".blocks")) return 2;
                } else {
                    std::ofstream report(std::string(audit) + "/" + label + ".report");
                    report << "matched frames " << frame + 1 << '\n' << core.native_report();
                    report.close();
                    if (!report) return 2;
                }
            }
            if (!reference) {
                if (label == "DOINK_versus" && !compare_arena_restore(core, script, trace)) {
                    std::fprintf(stderr, "the original camera flash did not restore directly\n");
                    return 1;
                }
                std::printf("%s: %u frames matched to first result, winner %u, %u roster/mode frames\n",
                            label.c_str(), frame + 1, winner, matched);
            }
            return 0;
        }
    }
    std::fprintf(stderr, "%s missing match result\n", label.c_str());
    return 1;
}

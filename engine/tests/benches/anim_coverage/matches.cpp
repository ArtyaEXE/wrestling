// Replay legal cabinet input and record which original animation handlers these matches actually dispatch.
#include "core.h"
#include "script.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

int main(int argc, char **argv)
{
    using namespace wwf;
    if (argc < 5) return 2;
    const std::string fighter = argv[1], mode = argv[3], label = fighter + "_" + mode;
    const unsigned wrestler = unsigned(std::stoul(argv[2]));
    const bool solo = mode == "solo", rumble = mode == "rumble";
    InputScript script;
    std::string error;
    for (int i = 4; i < argc; ++i) {
        if (std::string(argv[i]) != "--input" || ++i >= argc || !script.add(argv[i],error)) {
            std::fprintf(stderr,"invalid coverage input %s\n",error.c_str()); return 2;
        }
    }
    script.set_monkey(271 + 17*wrestler + (solo ? 1 : rumble ? 2 : 3), 3000, solo ? 1 : 2);
    if (!script.set_combos(WWF_BENCH_COMBOS, fighter, error)) {
        std::fprintf(stderr,"%s\n",error.c_str()); return 2;
    }
    constexpr unsigned frames = 10000;
    std::vector<uint64_t> trace;
    unsigned matched = 0;
    std::array<uint32_t,131> handlers{};
    const std::string profile = label + ".dispatch";
    for (bool native : {false,true}) {
        CoreConfig cfg;
        cfg.gen_dir = "../../xlat/gen"; cfg.prog_dir = "../../xlat"; cfg.img_dir = WWF_BENCH_IMAGES;
        cfg.skip_selftest = cfg.free_play = false; cfg.natives = native;
        Core core;
        if (!core.init(cfg,error)) { std::fprintf(stderr,"%s\n",error.c_str()); return 2; }
        const auto table = core.symbol("__blk185#ani_commands"), roster = core.symbol("process_ptrs");
        const auto players = core.symbol("PSTATUS"), cooperative = core.symbol("royal_rumble");
        if (!table || !roster || !players || !cooperative) return 2;
        core.enable_original_block_profile();
        if (native) {
            if (!core.enable_gameplay_block_profile()) return 2;
        } else {
            for (unsigned id = 0; id < handlers.size(); ++id) handlers[id] = core.peek32(table + 32*id);
            core.enable_dispatch_profile();
            trace.reserve(frames);
        }
        for (unsigned frame = 0; frame < frames; ++frame) {
            ArcadeInput input{}; script.apply(frame, input);
            if (!core.step(input)) {
                std::fprintf(stderr,"%s frame %u %s\n",label.c_str(),frame,core.error().c_str()); return native ? 1 : 2;
            }
            const auto hash = core.game_hash();
            if (native && hash != trace[frame]) {
                std::fprintf(stderr,"%s first mismatch at frame %u\n",label.c_str(),frame); return 1;
            }
            if (!native) {
                trace.push_back(hash);
                if (frame >= 3000 && core.game_state() == 4) {
                    const auto first = core.peek32(roster);
                    if (first && (core.peek32(first+eq::plyr::WRESTLERNUM)&0xffff) == wrestler &&
                        (core.peek32(players)&3) == (solo ? 1u : 3u) &&
                        bool(core.peek32(cooperative)&0xffff) == rumble) ++matched;
                }
            }
        }
        if (native && !core.write_gameplay_block_profile(label + ".game-blocks")) return 2;
        if (!core.write_original_block_profile(label + (native ? ".original-blocks" : ".reference-blocks"))) return 2;
        if (!native && !core.write_dispatch_profile(profile)) return 2;
    }
    if (matched < 500) {
        std::fprintf(stderr,"%s verified the selected fighter and mode on only %u frames\n",label.c_str(),matched);
        return 2;
    }
    std::ifstream input(profile);
    std::ofstream counts(label+".commands");
    if (!input || !counts) return 2;
    std::array<uint64_t,131> totals{};
    std::string line;
    while (std::getline(input,line)) {
        uint64_t calls; uint32_t address;
        std::istringstream fields(line);
        if (!(fields >> calls >> std::hex >> address)) return 2;
        for (unsigned id = 0; id < handlers.size(); ++id)
            if (handlers[id] == address) totals[id] = calls;
    }
    for (unsigned id = 0; id < totals.size(); ++id) counts << id << ' ' << totals[id] << '\n';
    std::printf("%s matched %u frames, selected fighter and mode confirmed on %u frames\n",label.c_str(),frames,matched);
    return counts.good() ? 0 : 2;
}

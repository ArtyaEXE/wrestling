#include "../screen_process.h"

namespace {
using namespace wwf;
using screen_bench::Process;
namespace W = eq::plyr;

constexpr unsigned frames = 180, save_frame = 45;
constexpr auto resumed = "animation-resumed.fwm3";

ArcadeInput input_for_frame(unsigned frame)
{
    ArcadeInput input;
    if (frame < 32) input.player[0] = BTN_RIGHT;
    else if (frame < 64) input.player[0] = BTN_LEFT;
    else if (frame < 124 && frame % 12 < 3) input.player[0] = BTN_PUNCH;
    return input;
}

bool run_native(const char *file, unsigned first, unsigned last, const std::array<uint64_t, frames> &hashes)
{
    Process player;
    if (!player.init(true, true) || !player.core.load_state(file)) return false;
    for (unsigned frame = first; frame < last; ++frame) {
        if (!player.core.step(input_for_frame(frame)) || player.core.game_hash() != hashes[frame] ||
            player.core.used_virtual_cpu()) {
            std::fprintf(stderr, "Saved animation differs at frame %u after loading %s\n", frame, file);
            return false;
        }
    }
    return last != save_frame || player.core.save_state(resumed);
}
} // namespace

int check_saved_animation()
{
    constexpr auto initial = "match_loop.state";
    std::array<uint64_t, frames> hashes;
    std::array<bool, 2> moved{};
    {
        Process board;
        if (!board.init(false, true) || !board.core.load_state(initial)) return 2;
        const auto roster = board.sym("process_ptrs");
        constexpr auto slots = wwf::eq::game::NUM_WRES;
        if (!board.core.peek32(roster)) return 2;
        const auto track_state = [&] {
            using TrackState = std::array<uint32_t, 3>;
            std::array<std::array<TrackState, 2>, wwf::eq::game::NUM_WRES> result{};
            for (unsigned slot = 0; slot < slots; ++slot) {
                const auto fighter = board.core.peek32(roster + 32 * slot);
                if (!fighter) continue;
                result[slot][0] = {board.core.peek32(fighter + W::ANIPC), board.word(fighter + W::ANICNT),
                                   board.core.peek32(fighter + W::CUR_FRAME)};
                result[slot][1] = {board.core.peek32(fighter + W::ANIPC2), board.word(fighter + W::ANICNT2),
                                   board.core.peek32(fighter + W::CUR_FRAME2)};
            }
            return result;
        };
        auto previous = track_state();
        for (unsigned frame = 0; frame < frames; ++frame) {
            if (!board.core.step(input_for_frame(frame))) return 2;
            const auto positions = track_state();
            for (unsigned slot = 0; slot < slots; ++slot)
                for (unsigned track = 0; track < moved.size(); ++track)
                    moved[track] |= positions[slot][track][0] && positions[slot][track] != previous[slot][track];
            previous = positions;
            hashes[frame] = board.core.game_hash();
        }
    }
    if (!moved[0] || !moved[1]) {
        std::fprintf(stderr, "The reference match only advanced tracks %d/%d\n", moved[0], moved[1]);
        return 2;
    }
    if (!run_native(initial, 0, save_frame, hashes) || !run_native(resumed, save_frame, frames, hashes)) return 1;
    std::remove(resumed);
    std::printf("Both animation tracks moved and %u frames matched through original and native FWM3 saves\n", frames);
    return 0;
}

#pragma once
#include "game/switch_input.h"
#include "game/native_entries.h"

namespace wwf::game {
// A three-edge move starts with a one-tick sleep. Its gate runs after that sleep,
// on rejected input, and after recovery. A gate can request the extra entry sleep.
struct MoveSequence {
    const char *entry;
    uint32_t edges[3], ignored[3], window;
    const char *wake_names[5]; // Gate, three input wakes and recovery.
    uint32_t wakes[5], prcslp;

    int restart(gsp_t *c) const { return sleep(c, prcslp, 1, wakes[0]); }
    int listen(gsp_t *c) const
    {
        arm_input_window(c);
        return sleep(c, prcslp, 1, wakes[1]);
    }
    int recover(gsp_t *c, unsigned ticks) const { return sleep(c, prcslp, ticks, wakes[4]); }
};

template<auto &move, auto gate, auto finish, bool window_sets_flags = true>
struct ThreeEdgeInput {
    template<unsigned index>
    static int input(gsp_t *c)
    {
        const auto &seq = move.sequence;
        const auto window = resume_input_window(c);
        switch (read_switch_edge(c, window, seq.edges[index], seq.ignored[index])) {
        case SwitchEdge::expired:
        case SwitchEdge::pending:
        case SwitchEdge::wrong: return gate(c, move, window.fighter);
        case SwitchEdge::waiting: return sleep(c, seq.prcslp, 1, seq.wakes[index + 1]);
        case SwitchEdge::matched: break;
        }
        if constexpr (index == 2) {
            return finish(c, move, window.fighter);
        } else {
            if constexpr (index == 0) {
                publish_input_window(c, seq.window);
                if constexpr (window_sets_flags) set_result_flags(c, seq.window);
            }
            return sleep(c, seq.prcslp, 1, seq.wakes[index + 2]);
        }
    }

    static bool bind(const Symbols &s)
    {
        auto &seq = move.sequence;
        seq.prcslp = s("PRCSLP");
        const auto entry = s(seq.entry);
        for (unsigned i = 0; i < 5; ++i) seq.wakes[i] = s(seq.wake_names[i]);
        if (!s.error.empty()) return false;
        const gsp_native_fn check = [](gsp_t *c){ return gate(c, move, resume_input_window(c).fighter); };
        const bool ok = register_native_entry(entry, [](gsp_t *c){ return move.sequence.restart(c); }, seq.entry) &&
                        register_native_entry(seq.wakes[0], check, seq.entry) &&
                        register_native_entry(seq.wakes[1], input<0>, seq.entry) &&
                        register_native_entry(seq.wakes[2], input<1>, seq.entry) &&
                        register_native_entry(seq.wakes[3], input<2>, seq.entry) &&
                        register_native_entry(seq.wakes[4], check, seq.entry);
        if (!ok) s.error = std::string("cannot register ") + seq.entry;
        return ok;
    }
};
}

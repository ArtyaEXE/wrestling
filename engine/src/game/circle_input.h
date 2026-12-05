#pragma once
#include "game/switch_input.h"
#include "game/native_entries.h"

namespace wwf::game {
// The two full-circle gestures have different starting directions and gates.
struct CircleSequence {
    const char *entry;
    uint32_t directions[8], ignored;
    const char *names[9]; // First wake checks the gate, then one wake per direction.
    uint32_t wakes[9], prcslp;
    int restart(gsp_t *c) const { return sleep(c, prcslp, 1, wakes[0]); }
    int listen(gsp_t *c) const { arm_input_window(c); return sleep(c, prcslp, 1, wakes[1]); }
};

template<CircleSequence &seq, auto start, auto gate, auto begin_window, auto finish>
struct CircleInput {
    template<size_t I>
    static int read(gsp_t *c)
    {
        const auto window = resume_input_window(c);
        const auto result = read_switch_edge(c, window, seq.directions[I], seq.ignored);
        if (result == SwitchEdge::waiting) return sleep(c, seq.prcslp, 1, seq.wakes[I + 1]);
        if (result != SwitchEdge::matched) return gate(c, window.fighter);
        if constexpr (I == 0) {
            if (!begin_window(c, window.fighter)) return seq.restart(c);
            publish_input_window(c, 61);
            set_result_flags(c, 61);
        }
        if constexpr (I == 7) return finish(c, window.fighter);
        else return sleep(c, seq.prcslp, 1, seq.wakes[I + 2]);
    }
    template<size_t... I>
    static bool bind(const Symbols &s, std::index_sequence<I...>)
    {
        seq.prcslp = s("PRCSLP");
        const auto entry = s(seq.entry);
        for (unsigned i = 0; i < 9; ++i) seq.wakes[i] = s(seq.names[i]);
        if (!s.error.empty()) return false;
        const bool ok = register_native_entry(entry, start, seq.entry) &&
                        register_native_entry(seq.wakes[0], [](gsp_t *c) {
                            return gate(c, resume_input_window(c).fighter);
                        }, seq.entry) &&
                        (register_native_entry(seq.wakes[I + 1], read<I>, seq.entry) && ...);
        if (!ok) s.error = std::string("cannot register ") + seq.entry;
        return ok;
    }
};
}

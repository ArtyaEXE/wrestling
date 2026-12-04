#pragma once
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
// The scheduler keeps the fighter and the input window in the sleeping task's
// context. The original slot layout is also the snapshot representation.
struct InputWake {
    uint32_t fighter;
    uint32_t ticks_left;
};

inline InputWake resume_input_window(gsp_t *c)
{
    if (c->running_slice != GSP_DIRECT_TASK) return {c->r[A8], c->r[A11]};
    const Process task(c);
    return {rd_long(c, task.base + eq::mproc::PA8), rd_long(c, task.base + eq::mproc::PA11)};
}

inline void publish_input_window(gsp_t *c, uint32_t ticks_left)
{
    // Preserve the original saved context at PRCSLP and the arguments inherited
    // by child tasks created before the watcher goes back to sleep.
    c->r[A11] = ticks_left;
}

inline void arm_input_window(gsp_t *c)
{
    publish_input_window(c, 0);
    c->z = 1;
}

// WAITSWITCH_DWN reads fresh buttons and opponent-relative stick edges.
// The shift sets carry; the stick load then supplies N and clears overflow.
inline uint32_t new_wrestler_switches(gsp_t *c, uint32_t fighter)
{
    const auto buttons = gsp_sll(c, rd_word(c, fighter + eq::plyr::BUT_VAL_DOWN), 4);
    c->r[A1] = rd_word(c, fighter + eq::plyr::STICK_REL_NEW);
    set_result_flags(c, c->r[A1]);
    return buttons | c->r[A1];
}

enum class SwitchEdge { expired, pending, waiting, wrong, matched };

// The first edge starts with a wrapping zero countdown. A deadline or an
// already queued move takes precedence over a fresh edge.
inline SwitchEdge read_switch_edge(gsp_t *c, uint32_t expected, uint32_t ignored)
{
    auto window = resume_input_window(c);
    auto &r = c->r;
    window.ticks_left = gsp_sub(c, window.ticks_left, 1, 0);
    publish_input_window(c, window.ticks_left);
    if (!window.ticks_left) return SwitchEdge::expired;
    r[A0] = rd_long(c, window.fighter + eq::plyr::SPECIAL_MOVE_ADDR);
    set_result_flags(c, r[A0]);
    if (r[A0]) return SwitchEdge::pending;
    r[A0] = new_wrestler_switches(c, window.fighter) & ~ignored;
    c->z = r[A0] == 0;
    if (!r[A0]) return SwitchEdge::waiting;
    return gsp_sub(c, r[A0], expected, 0) ? SwitchEdge::wrong : SwitchEdge::matched;
}
}

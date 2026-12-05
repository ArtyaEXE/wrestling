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

// Direct wakes use local values for move conditions. Legacy entries still
// publish the scratch registers and flags observable at a PRCSLP boundary.
class MoveInputCheck {
public:
    explicit MoveInputCheck(gsp_t *cpu) : cpu_(cpu), legacy_(cpu->running_slice != GSP_DIRECT_TASK) {}

    void publish(Reg reg, uint32_t value) const
    {
        if (legacy_) cpu_->r[reg] = value;
    }

    void flags(uint32_t value) const
    {
        if (legacy_) set_result_flags(cpu_, value);
    }

    void zero_flag(bool zero) const
    {
        if (legacy_) cpu_->z = zero;
    }

    void carry_flag(bool carry) const
    {
        if (legacy_) cpu_->c = carry;
    }

    uint32_t read_word(uint32_t address, Reg reg) const
    {
        const auto value = rd_word(cpu_, address);
        publish(reg, value);
        flags(value);
        return value;
    }

    uint32_t read_long(uint32_t address) const
    {
        return legacy_ ? load_field(cpu_, address, 1) : rd_long(cpu_, address);
    }

    uint32_t read_wrestler(uint32_t address) const
    {
        return legacy_ ? load_wrestler_at_slot(cpu_, address) : wrestler_at_slot(cpu_, address);
    }

    void write_word(uint32_t address, uint32_t value) const
    {
        if (legacy_) store_field(cpu_, address, 0, value);
        else wr_word(cpu_, address, value);
    }

    void write_long(uint32_t address, uint32_t value) const
    {
        if (legacy_) store_field(cpu_, address, 1, value);
        else wr_long(cpu_, address, value);
    }

    uint32_t add(uint32_t value, uint32_t amount) const
    {
        return legacy_ ? gsp_add(cpu_, value, amount, 0) : value + amount;
    }

    bool equal(uint32_t value, uint32_t expected) const
    {
        if (legacy_) gsp_sub(cpu_, value, expected, 0);
        return value == expected;
    }

    bool beyond(int32_t value, int32_t limit) const
    {
        if (legacy_) gsp_sub(cpu_, static_cast<uint32_t>(value), static_cast<uint32_t>(limit), 0);
        return value > limit;
    }

    bool below(int32_t value, int32_t limit) const
    {
        if (legacy_) gsp_sub(cpu_, static_cast<uint32_t>(value), static_cast<uint32_t>(limit), 0);
        return value < limit;
    }

    bool animation_locked(uint32_t fighter, Reg observed = A0) const
    {
        const auto mode = rd_word(cpu_, fighter + eq::plyr::ANIMODE);
        const bool locked = (mode & (1u << eq::anim::MODE_UNINT_BIT)) != 0;
        publish(observed, mode);
        flags(mode);
        zero_flag(!locked);
        return locked;
    }

    void set_mode_if_alive(uint32_t process, uint32_t mode) const
    {
        const auto address = process + eq::plyr::PLYRMODE;
        if (!equal(rd_word(cpu_, address), eq::plyr::MODE_DEAD)) write_word(address, mode);
        // The SETMODE macro restores A0 through field 1 and sets the load flags.
        if (legacy_) {
            cpu_->r[A0] = saved_register_value(cpu_, cpu_->r[A0]);
            set_result_flags(cpu_, cpu_->r[A0]);
        }
    }

private:
    gsp_t *cpu_;
    bool legacy_;
};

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
inline SwitchEdge read_switch_edge(gsp_t *c, InputWake window, uint32_t expected, uint32_t ignored)
{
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

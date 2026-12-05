#pragma once

#include "game/fighter_motion.h"

namespace wwf::game {

enum class DroneWord : unsigned {
    buttons, pressed_buttons, released_buttons, stick, pressed_stick, released_stick,
    charge_buttons, charge_ticks, delay, behavior, script_mode, seek_direction, seek_distance,
    skill, skill_variation, count
};
enum class DroneCursor : unsigned { action, charged_action };

// The player snapshot projects this state back into the original wrestler slot.
struct DroneState {
    uint16_t buttons, pressed_buttons, released_buttons, stick, pressed_stick, released_stick;
    uint16_t charge_buttons, charge_ticks;
    FighterLong charged_action;
    uint16_t delay;
    FighterLong action;
    uint16_t behavior, script_mode, seek_direction, seek_distance, skill, skill_variation;
};

class DroneStateView {
public:
    uint32_t word(DroneWord field) const;
    void set(DroneWord field, uint32_t value) const;
    uint32_t saved_command(DroneCursor cursor) const;
    void set_command(DroneCursor cursor, uint32_t command) const;

private:
    friend DroneStateView drone_state(gsp *, uint32_t);
    DroneStateView(gsp *cpu, uint32_t fighter, DroneState *state) : cpu_(cpu), fighter_(fighter), state_(state) {}

    gsp *cpu_;
    uint32_t fighter_;
    DroneState *state_;
};

DroneStateView drone_state(gsp *cpu, uint32_t fighter);

} // namespace wwf::game

#include "game/drone_script.h"
#include "game/game.h"

namespace wwf::game {

std::optional<DroneStep> read_drone_step(gsp_t *c, uint32_t address)
{
    const auto word = rd_word(c, address);
    const auto operand = address + 16;
    if (static_cast<int32_t>(word) >= 0)
        return DroneStep{address, DroneAction::input, operand + 16, word, rd_word(c, operand)};
    if (word & 0x4000)
        return DroneStep{address, DroneAction::pause, operand, word << 18, 0};
    switch (word & 0x3fff) {
    case 1: return DroneStep{address, DroneAction::seek, operand, 0, 0};
    case 2: return DroneStep{address, DroneAction::abort_by_skill, operand + 32, rd_long(c, operand), 0};
    case 3: return DroneStep{address, DroneAction::wait, operand, 0, 0};
    case 4: return DroneStep{address, DroneAction::abort_on_block, operand, 0, 0};
    case 5: return DroneStep{address, DroneAction::call, operand + 32, rd_long(c, operand), 0};
    case 6: return DroneStep{address, DroneAction::random_jump, operand + 48,
                             rd_word(c, operand), rd_long(c, operand + 16)};
    case 7: return DroneStep{address, DroneAction::jump, operand + 32, rd_long(c, operand), 0};
    default: return DroneStep{address, DroneAction::code, operand, operand, word & 0x3fff};
    }
}

bool run_unbound_drone_action(gsp_t *c, uint32_t target, DroneAction action)
{
    return action == DroneAction::code ? gsp_run_until(c, target, kGspBack) != 0 : call(c, target);
}
}

#pragma once
#include <cstdint>
#include <optional>
#include "cpu/gsp.h"

namespace wwf::game {

enum class DroneAction : uint32_t {
    input, pause, seek, abort_by_skill, wait, abort_on_block,
    charge, check_run, call, random_jump, jump, code
};

struct DroneStep {
    uint32_t address;
    DroneAction action;
    uint32_t next, first, second;
};

std::optional<DroneStep> read_drone_step(gsp_t *c, uint32_t address);
bool run_unbound_drone_action(gsp_t *c, uint32_t target, DroneAction action);

}

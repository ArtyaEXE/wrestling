#include "game/drone_script.h"
#include <algorithm>
#include <iterator>

namespace wwf::game {
namespace {
#include "xlat/drone_scripts.inc"

void bad_drone_script(gsp_t *c, uint32_t address)
{
    if (c->stop) return;
    c->fault = "invalid drone script transition";
    c->fault_pc = address;
    c->stop = 1;
}
}

std::optional<DroneStep> read_drone_step(gsp_t *c, uint32_t address)
{
    const auto end = std::end(kDroneSteps);
    const auto step = std::lower_bound(std::begin(kDroneSteps), end, address,
                                       [](const auto &row, uint32_t cursor) { return row.address < cursor; });
    if (step != end && step->address == address) return *step;
    bad_drone_script(c, address);
    return std::nullopt;
}

bool run_unbound_drone_action(gsp_t *c, uint32_t target, DroneAction)
{
    bad_drone_script(c, target);
    return false;
}
}

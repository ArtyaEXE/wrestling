#pragma once
#include "game/ropes.h"

namespace wwf::game::rope_command {
struct Tables {
    uint32_t banks, table, single_spring, double_spring, wake;
};
extern Tables commands;
extern native::Probe missing, absent, spring, bounce, started, high, normal;
}

#pragma once

namespace wwf::game {
inline bool private_coop = false;
// Both clients confirm this choice from the host's synchronized controller input.
inline bool coop_cpu_teammate = false;
constexpr unsigned coop_enemy_first = 2, coop_enemy_count = 3;
constexpr unsigned coop_ally_slot = coop_enemy_first + coop_enemy_count;
}

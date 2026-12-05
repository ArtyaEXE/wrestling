#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {

enum class DroneDistance { short_range, middle_range, long_range };
enum class DroneFighterScript { combo, taunt };
enum class DroneRule { getup, block, misses, hold, reversal, repeat };

struct DroneModeTable {
    uint32_t source, first, count;
};

struct DroneModeMatch {
    int32_t own, opponent;
    uint32_t options;
};

struct DroneOptions {
    uint32_t address;
    int32_t last; // Negative lists offer fewer choices at high skill.
    uint32_t first;
};

struct DroneCharge {
    uint32_t source;
    int32_t buttons, delay;
};

struct DroneScriptChoice {
    uint32_t source, script;
};

struct DroneRuleTable {
    uint32_t source;
    const int16_t *values;
    uint32_t count;
};

void bind_drone_tables(const Symbols &s);
std::optional<DroneModeMatch> match_drone_modes(gsp_t *c, DroneDistance distance, uint32_t character,
                                             uint32_t own, uint32_t opponent);
std::optional<DroneOptions> read_drone_options(gsp_t *c, uint32_t address);
uint32_t read_drone_choice(gsp_t *c, const DroneOptions &options, uint32_t index);
std::optional<DroneCharge> read_drone_charge(gsp_t *c, uint32_t character, uint32_t choice);
DroneScriptChoice read_drone_character_script(gsp_t *c, DroneFighterScript kind, uint32_t character);
uint32_t read_drone_rule(gsp_t *c, DroneRule rule, uint32_t index, uint32_t source = 0);

}

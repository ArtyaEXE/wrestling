#include "game/drone_script.h"
#include "game/drone_tables.h"
#include <algorithm>
#include <iterator>

namespace wwf::game {
namespace {
#include "xlat/drone_scripts.inc"
#include "xlat/drone_tables.inc"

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

void bind_drone_tables(const Symbols &) {}

std::optional<DroneModeMatch> match_drone_modes(gsp_t *c, DroneDistance distance, uint32_t character,
                                             uint32_t own, uint32_t opponent)
{
    const auto band = static_cast<unsigned>(distance);
    const auto &roster = kDroneModeTables[band];
    if (character >= std::size(roster)) {
        bad_drone_script(c, kDroneDistanceSources[band]);
        return std::nullopt;
    }
    const auto &table = roster[character];
    const auto first = kDroneModeMatches + table.first;
    const auto end = first + table.count;
    const auto match = std::find_if(first, end, [&](const DroneModeMatch &row) {
        return (row.own < 0 || static_cast<uint32_t>(row.own) == own) &&
               (row.opponent < 0 || static_cast<uint32_t>(row.opponent) == opponent);
    });
    if (match != end) return *match;
    bad_drone_script(c, table.source);
    return std::nullopt;
}

std::optional<DroneOptions> read_drone_options(gsp_t *c, uint32_t address)
{
    const auto end = std::end(kDroneOptions);
    const auto list = std::lower_bound(std::begin(kDroneOptions), end, address,
                                       [](const auto &row, uint32_t cursor) { return row.address < cursor; });
    if (list != end && list->address == address) return *list;
    bad_drone_script(c, address);
    return std::nullopt;
}

uint32_t read_drone_choice(gsp_t *c, const DroneOptions &options, uint32_t index)
{
    const auto last = static_cast<uint32_t>(options.last);
    const auto limit = options.last < 0 ? 0u - last : last;
    if (index <= limit && options.first < std::size(kDroneOptionScripts) &&
        index < std::size(kDroneOptionScripts) - options.first)
        return kDroneOptionScripts[options.first + index];
    bad_drone_script(c, options.address);
    return 0;
}

std::optional<DroneCharge> read_drone_charge(gsp_t *c, uint32_t character, uint32_t choice)
{
    if (character < std::size(kDroneCharges) / 2 && choice < 2) return kDroneCharges[2 * character + choice];
    bad_drone_script(c, kDroneChargeSource);
    return std::nullopt;
}

DroneScriptChoice read_drone_character_script(gsp_t *c, DroneFighterScript kind, uint32_t character)
{
    const auto &table = kind == DroneFighterScript::combo ? kDroneCombo : kDroneTaunt;
    const auto source = kind == DroneFighterScript::combo ? kDroneComboSource : kDroneTauntSource;
    if (character < std::size(table)) return {source + 32 * character, table[character]};
    bad_drone_script(c, source);
    return {};
}

uint32_t read_drone_rule(gsp_t *c, DroneRule rule, uint32_t index, uint32_t source)
{
    const auto &table = kDroneRules[static_cast<unsigned>(rule)];
    if ((!source || source == table.source) && index < table.count) {
        const auto value = table.values[index];
        return c->fe[0] ? static_cast<uint32_t>(value) : static_cast<uint16_t>(value);
    }
    bad_drone_script(c, source ? source : table.source);
    return 0;
}
}

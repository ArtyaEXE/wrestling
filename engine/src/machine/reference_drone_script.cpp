#include "game/drone_script.h"
#include "game/drone_tables.h"

namespace wwf::game {
namespace {
struct DroneRomTables {
    uint32_t distances[3], charge, combo, taunt, rules[6];
} tables;
}

void bind_drone_tables(const Symbols &s)
{
    tables = {{s("__blk186#wnshort_t"), s("__blk186#wnmed_t"), s("__blk186#wnlong_t")},
              s("__blk389#wres_t"), s("__blk412#wres_t"), s("__blk541#taunt_t"),
              {s("__blk186#getup_t"), s("__blk186#blkbase_t"), s("__blk186#blkatk_t"),
               s("sklhhdly_t"), s("sklhrdly_t"), s("sklrep_t")}};
}

std::optional<DroneModeMatch> match_drone_modes(gsp_t *c, DroneDistance distance, uint32_t character,
                                             uint32_t own, uint32_t opponent)
{
    auto cursor = rd_long(c, tables.distances[static_cast<unsigned>(distance)] + 32 * character);
    for (unsigned i = 0; i < 26 * 26 + 1; ++i, cursor += 48) {
        const int32_t own_tag = static_cast<int8_t>(gsp_rd(c, cursor, 8));
        const int32_t opponent_tag = static_cast<int8_t>(gsp_rd(c, cursor + 8, 8));
        if ((own_tag < 0 || static_cast<uint32_t>(own_tag) == own) &&
            (opponent_tag < 0 || static_cast<uint32_t>(opponent_tag) == opponent))
            return DroneModeMatch{own_tag, opponent_tag, rd_long(c, cursor + 16)};
    }
    return std::nullopt;
}

std::optional<DroneOptions> read_drone_options(gsp_t *c, uint32_t address)
{
    return DroneOptions{address, static_cast<int32_t>(rd_word(c, address)), 0};
}

uint32_t read_drone_choice(gsp_t *c, const DroneOptions &options, uint32_t index)
{
    return rd_long(c, options.address + 16 + 32 * index);
}

std::optional<DroneCharge> read_drone_charge(gsp_t *c, uint32_t character, uint32_t choice)
{
    const auto source = rd_long(c, tables.charge + 64 * character + 32 * choice);
    return DroneCharge{source, static_cast<int32_t>(rd_word(c, source)),
                       static_cast<int32_t>(rd_word(c, source + 16))};
}

DroneScriptChoice read_drone_character_script(gsp_t *c, DroneFighterScript kind, uint32_t character)
{
    const auto table = kind == DroneFighterScript::combo ? tables.combo : tables.taunt;
    const auto address = table + 32 * character;
    return {address, rd_long(c, address)};
}

uint32_t read_drone_rule(gsp_t *c, DroneRule rule, uint32_t index, uint32_t source)
{
    const auto base = source ? source : tables.rules[static_cast<unsigned>(rule)];
    return rd_word(c, base + 16 * index);
}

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

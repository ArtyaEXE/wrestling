#include "game/drone_script.h"
#include "game/drone_state.h"
#include "game/drone_tables.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <cstdio>
#include <cstdlib>
#include <tuple>

namespace {
using namespace wwf;
using namespace wwf::game;
#include "xlat/drone_scripts.inc"
#include "xlat/drone_tables.inc"

bool no_cpu(const gsp_t &c)
{
    return !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls && !c.traps;
}

auto fields(const DroneStep &step)
{
    return std::tie(step.address, step.action, step.next, step.first, step.second);
}

bool erase_rom(machine::Machine &m, uint32_t address, size_t count)
{
    const auto start = (address - machine::kRomBase) / 8;
    if (address < machine::kRomBase || start + count > m.rom.size()) return false;
    std::fill_n(m.rom.begin() + start, count, 0);
    return true;
}

bool erase_drone_tables(machine::Machine &m)
{
    for (const auto source : kDroneDistanceSources)
        if (!erase_rom(m, source, 9 * sizeof(uint32_t))) return false;
    for (const auto &roster : kDroneModeTables) for (const auto &table : roster)
        if (!erase_rom(m, table.source, 6 * table.count)) return false;
    for (const auto &options : kDroneOptions)
        if (!erase_rom(m, options.address, 2 + 4 * (std::abs(options.last) + 1))) return false;
    for (const auto &charge : kDroneCharges)
        if (charge.source && !erase_rom(m, charge.source, 4)) return false;
    for (const auto &rule : kDroneRules)
        if (!erase_rom(m, rule.source, 2 * rule.count)) return false;
    return erase_rom(m, kDroneChargeSource, 18 * sizeof(uint32_t)) &&
           erase_rom(m, kDroneComboSource, sizeof kDroneCombo) &&
           erase_rom(m, kDroneTauntSource, sizeof kDroneTaunt);
}

bool check_drone_selections(gsp_t *c)
{
    unsigned cases = 0;
    for (unsigned band = 0; band < std::size(kDroneModeTables); ++band) {
        const auto &roster = kDroneModeTables[band];
        for (unsigned character = 0; character < std::size(roster); ++character) {
            const auto &table = roster[character];
            for (int32_t own = 0; own < 26; ++own) for (int32_t opponent = 0; opponent < 26; ++opponent) {
                size_t match = table.first;
                for (; match < table.first + table.count; ++match) {
                    const auto &row = kDroneModeMatches[match];
                    if ((row.own == own || row.own < 0) && (row.opponent == opponent || row.opponent < 0)) break;
                }
                if (match == table.first + table.count) return false;
                const auto &expected = kDroneModeMatches[match];
                const auto actual = match_drone_modes(c, static_cast<DroneDistance>(band), character, own, opponent);
                if (!actual || std::tie(actual->own, actual->opponent, actual->options) !=
                               std::tie(expected.own, expected.opponent, expected.options)) {
                    std::fprintf(stderr, "Drone mode choice differs at distance %u fighter %u modes %d/%d\n",
                                 band, character, own, opponent);
                    return false;
                }
                ++cases;
            }
        }
    }
    for (const auto &list : kDroneOptions) {
        const auto actual = read_drone_options(c, list.address);
        if (!actual || actual->last != list.last) return false;
        for (int32_t i = 0; i <= std::abs(list.last); ++i)
            if (read_drone_choice(c, *actual, i) != kDroneOptionScripts[list.first + i]) return false;
    }
    for (unsigned i = 0; i < std::size(kDroneCharges); ++i) {
        const auto expected = kDroneCharges[i];
        const auto actual = read_drone_charge(c, i / 2, i % 2);
        if (!actual || std::tie(actual->source, actual->buttons, actual->delay) !=
                       std::tie(expected.source, expected.buttons, expected.delay)) return false;
    }
    for (unsigned i = 0; i < std::size(kDroneCombo); ++i) {
        const auto combo = read_drone_character_script(c, DroneFighterScript::combo, i);
        const auto taunt = read_drone_character_script(c, DroneFighterScript::taunt, i);
        if (combo.source != kDroneComboSource + 32 * i || combo.script != kDroneCombo[i] ||
            taunt.source != kDroneTauntSource + 32 * i || taunt.script != kDroneTaunt[i]) return false;
    }
    for (unsigned i = 0; i < std::size(kDroneRules); ++i) {
        const auto &rule = kDroneRules[i];
        for (unsigned skill = 0; skill < rule.count; ++skill) {
            const auto source = i == static_cast<unsigned>(DroneRule::repeat) ? rule.source : 0;
            if (read_drone_rule(c, static_cast<DroneRule>(i), skill, source) !=
                static_cast<uint32_t>(rule.values[skill])) return false;
        }
    }
    std::printf("%u drone mode and distance checks; %zu choice lists, %zu scripts and all charge and skill rows matched\n",
                cases, std::size(kDroneOptions), std::size(kDroneOptionScripts));
    return true;
}

bool check_drone_state(machine::Machine &m)
{
    namespace P = eq::plyr;
    constexpr uint32_t fields[] = {
        P::DRN_BUT, P::DRN_BUTDT, P::DRN_BUTUT, P::DRN_JOY, P::DRN_JOYDT, P::DRN_JOYUT,
        P::DRN_BUTCHRG, P::DRN_BUTCHRGDLY, P::DRN_DELAY, P::DRN_MODE, P::DRN_SPMODE,
        P::DRN_SEEKDIR, P::DRN_SEEKDIST, P::DRN_SKILL, P::DRN_SKILLRNDM,
    };
    static_assert(std::size(fields) == static_cast<unsigned>(DroneWord::count));
    auto &cpu = m.cpu;
    const auto first = m.symbol("SPRCSTR");
    if (!first || !cpu.camera_ram_base) return false;
    for (unsigned slot = 0; slot < m.drones.size(); ++slot) {
        const auto fighter = first + slot * eq::mproc::SPRCSIZ;
        const auto state = drone_state(&cpu, fighter);
        for (unsigned i = 0; i < std::size(fields); ++i) {
            const auto field = static_cast<DroneWord>(i);
            const auto value = 0x8000u + i + 32 * slot;
            state.set(field, value);
            if (gsp_rd(&cpu, fighter + fields[i], 16) != value || state.word(field) != gsp_sext(value, 16))
                return false;
        }
        const auto action = kDroneSteps[slot].address;
        const auto charge = kDroneSteps[slot + 1].address;
        state.set_command(DroneCursor::charged_action, charge);
        gsp_wr(&cpu, fighter + P::DRN_ACT_p, 16, action & 0xffff);
        gsp_wr(&cpu, fighter + P::DRN_ACT_p + 16, 16, action >> 16);
        if (state.saved_command(DroneCursor::action) != action || rd_long(&cpu, fighter + P::DRN_BUTCHRG_p) != charge)
            return false;
        if (m.drones[slot].action.read() != action || m.drones[slot].charged_action.read() != charge) return false;

        const auto start = fighter + P::DRN_BUT;
        const auto end = fighter + P::DRN_SKILLRNDM + 16;
        // Writes straddling either boundary update both the fighter and adjacent original RAM.
        gsp_wr(&cpu, start - 8, 16, 0x1267);
        gsp_wr(&cpu, end - 8, 16, 0x3478);
        if (gsp_rd(&cpu, start - 8, 16) != 0x1267 || gsp_rd(&cpu, end - 8, 16) != 0x3478 ||
            state.word(DroneWord::buttons) != 0xffff8012u)
            return false;

        const auto offset = (start - machine::kRamBase) / 8;
        std::array<uint8_t, sizeof(DroneState)> image{};
        auto *saved = image.data();
        m.visit_game_ram(offset, offset + image.size(), [&](const uint8_t *data, size_t count) {
            std::copy_n(data, count, saved);
            saved += count;
        });
        std::copy(image.begin(), image.end(), m.ram.begin() + offset);
        m.drones[slot] = {};
        m.restore_fighter_motion();
        if (state.saved_command(DroneCursor::action) != action ||
            state.saved_command(DroneCursor::charged_action) != charge ||
            state.word(DroneWord::buttons) != 0xffff8012u ||
            state.word(DroneWord::skill_variation) != 0x7800u + 14 + 32 * slot)
            return false;
    }
    std::printf("%zu drone slots matched the FWM3 projection, including split writes\n", m.drones.size());
    return no_cpu(cpu);
}
}

int check_command_table()
{
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto &cpu = m.cpu;
    gsp_set_st(&cpu, 0x30);
    const auto charge = m.symbol("drone_chrg"), check_run = m.symbol("drone_chkrun");
    if (!charge || !check_run) return 2;
    const SymbolLookup lookup = [&](const char *name) { return m.symbol(name); };
    bind_drone_tables(Symbols{lookup, error});
    if (!error.empty()) return 2;
    const bool reference = gsp_nmodules != 0;
    if (!reference) {
        if (!erase_drone_tables(m)) return 2;
        for (const auto &command : kDroneSteps) {
            const auto count = (command.next - command.address) / 8;
            if (!erase_rom(m, command.address, count)) return 2;
        }
    }
    for (const auto &expected : kDroneSteps) {
        auto decoded = read_drone_step(&cpu, expected.address);
        if (decoded && decoded->action == DroneAction::call) {
            if (decoded->first == charge) decoded->action = DroneAction::charge;
            if (decoded->first == check_run) decoded->action = DroneAction::check_run;
        }
        if (!decoded || fields(*decoded) != fields(expected)) {
            std::fprintf(stderr, "Drone command differs at %08x (%s)\n", expected.address,
                         reference ? "reference" : "standalone");
            return 1;
        }
    }
    if (!check_drone_selections(&cpu)) return 1;
    if (!reference) {
        if (!check_drone_state(m)) {
            std::fprintf(stderr, "Drone state projection differs\n");
            return 1;
        }
        const auto invalid = kDroneSteps[0].address + 1;
        if (read_drone_step(&cpu, invalid) || !cpu.stop || cpu.fault_pc != invalid || !no_cpu(cpu)) return 1;
        cpu.stop = 0;
        if (read_drone_rule(&cpu, DroneRule::getup, 30) || !cpu.stop ||
            cpu.fault_pc != kDroneRules[0].source || !no_cpu(cpu)) return 1;
    }
    std::printf("%zu drone commands matched %s\n", std::size(kDroneSteps),
                reference ? "the original decoder" : "with script data erased; an invalid cursor was rejected");
    return 0;
}

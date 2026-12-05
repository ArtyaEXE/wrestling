#include "game/drone_script.h"
#include "machine/machine.h"
#include <cstdio>
#include <tuple>

namespace {
using namespace wwf;
using namespace wwf::game;
#include "xlat/drone_scripts.inc"

bool no_cpu(const gsp_t &c)
{
    return !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls && !c.traps;
}

auto fields(const DroneStep &step)
{
    return std::tie(step.address, step.action, step.next, step.first, step.second);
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
    const bool reference = gsp_nmodules != 0;
    if (!reference) {
        for (const auto &command : kDroneSteps) {
            const auto start = (command.address - machine::kRomBase) / 8;
            const auto count = (command.next - command.address) / 8;
            if (start + count > m.rom.size()) return 2;
            std::fill_n(m.rom.begin() + start, count, 0);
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
    if (!reference) {
        const auto invalid = kDroneSteps[0].address + 1;
        if (read_drone_step(&cpu, invalid) || !cpu.stop || cpu.fault_pc != invalid || !no_cpu(cpu)) return 1;
    }
    std::printf("%zu drone commands matched %s\n", std::size(kDroneSteps),
                reference ? "the original decoder" : "with script data erased; an invalid cursor was rejected");
    return 0;
}

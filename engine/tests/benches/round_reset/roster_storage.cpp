#include "game/game.h"
#include "machine/machine.h"
#include <cstdio>

namespace {
using namespace wwf;
using namespace wwf::game;

uint32_t field(machine::Machine &m, uint32_t address, int bits)
{
    game_ram_bytes = m.ram.data();
    return gsp_rd(&m.cpu, address, bits);
}

void put(machine::Machine &m, uint32_t address, int bits, uint32_t value)
{
    game_ram_bytes = m.ram.data();
    gsp_wr(&m.cpu, address, bits, value);
}

bool same_slots(machine::Machine &board, machine::Machine &game)
{
    const auto first = board.symbol("process_ptrs");
    for (int offset = -31; offset < static_cast<int>(GSP_ROSTER_BITS) + 32; ++offset) {
        for (int bits : {1, 8, 16, 23, 32}) {
            if (field(board, first + offset, bits) != field(game, first + offset, bits)) {
                std::fprintf(stderr, "Roster projection differs at bit %d, width %d\n", offset, bits);
                return false;
            }
        }
    }
    return true;
}
}  // namespace

int check_roster_storage()
{
    machine::Machine board, game;
    std::string error;
    if (!board.init("../../xlat", error) || !game.init("../../xlat", error) ||
        !game.bind_process_pool(error) || !game.bind_roster(error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    const auto first = board.symbol("process_ptrs");
    const auto raw = game.ram.data() + (first - machine::kRamBase) / 8;
    std::fill_n(raw, GSP_ROSTER_BITS / 8, 0xa5);
    const auto fault = [](const char *message) { std::fprintf(stderr, "%s\n", message); return 1; };
    for (unsigned index = 0; index < GSP_ROSTER_COUNT; ++index) {
        const auto address = first + index * 32;
        const uint32_t handle = index & 1 ? 0 : 0x8131a000u + index;
        put(board, address, 32, handle);
        set_wrestler_at_slot(&game.cpu, address, handle);
        if (wrestler_process_at(&game.cpu, index) != handle)
            return fault("Roster slot did not read back the assigned wrestler");
        game.cpu.fs[1] = 16;
        game.cpu.fe[1] = 1;
        game.cpu.c = game.cpu.v = 1;
        const uint32_t expected = handle ? 0xffffa000u + index : 0;
        if (observe_wrestler_at_slot(&game.cpu, address) != expected ||
            game.cpu.z != (expected == 0) || game.cpu.n != (expected != 0) || !game.cpu.c || game.cpu.v)
            return fault("Roster observations changed compatibility flags or field width");
    }
    for (int offset = -31; offset < static_cast<int>(GSP_ROSTER_BITS) + 32; ++offset) {
        const auto value = 0x5e93d682u * (offset + 32);
        const int bits = (offset + 31) % 32 + 1;
        put(board, first + offset, bits, value);
        put(game, first + offset, bits, value);
    }
    if (!std::all_of(raw, raw + GSP_ROSTER_BITS / 8, [](auto byte) { return byte == 0xa5; }))
        return fault("Roster writes used old work RAM");
    if (!same_slots(board, game)) return 1;

    for (auto *writer : {&board, &game}) {
        constexpr auto path = "roster-round-trip.fwm3";
        if (!writer->save_state(path, "")) return fault("Unable to save roster snapshot");
        for (auto *target : {&board, &game}) {
            if (!target->load_state(path)) return fault("Unable to load roster snapshot");
            if (!same_slots(board, game)) return 1;
        }
        std::remove(path);
    }
    std::printf("Seven wrestler slots preserve projected fields at both boundaries and four FWM3 save/load pairs\n");
    return 0;
}

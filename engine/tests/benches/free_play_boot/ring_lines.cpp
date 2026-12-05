#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

int check_ring_lines()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    for (auto *m : {&original, &port}) {
        std::fill(m->ram.begin(), m->ram.end(), 0xa5);
        gsp_set_st(&m->cpu, 0x30);
        m->cpu.r[SP] = eq::sys::STCKST;
    }
    gsp_native_clear();
    game_ram_bytes = original.ram.data();
    if (!call(&original.cpu, original.symbol("set_up_line_tables"))) return 2;
    // The original used two return slots while building the tables.
    const auto stack = (eq::sys::STCKST - machine::kRamBase) / 8;
    std::fill_n(original.ram.begin() + stack - 8, 8, 0xa5);

    game_ram_bytes = port.ram.data();
    const SymbolLookup lookup = [&](const char *name) { return port.symbol(name); };
    if (!initialize_ring_lines(&port.cpu, {lookup, error})) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const auto mismatch = std::mismatch(original.ram.begin(), original.ram.end(), port.ram.begin());
    if (mismatch.first != original.ram.end()) {
        const auto offset = static_cast<unsigned>(mismatch.first - original.ram.begin());
        std::fprintf(stderr, "ring table RAM %08x: original %02x, C++ %02x\n", machine::kRamBase + offset * 8,
                     *mismatch.first, *mismatch.second);
        return 1;
    }

    const auto point = original.symbol("calc_line_pt"), object = port.symbol("OBJSTR");
    if (!point || !object) return 2;
    unsigned samples = 0;
    for (const char *name : {"vln_right_rope", "vln_left_rope", "vln_right_matedge", "vln_left_matedge",
                             "vln_right_matedge2", "vln_left_matedge2", "vln_right_fence", "vln_left_fence"}) {
        const auto table = original.symbol(name);
        if (!table) return 2;
        game_ram_bytes = original.ram.data();
        const int top = rd_word(&original.cpu, table + 16), bottom = rd_word(&original.cpu, table + 48);
        for (int z = top - 1; z <= bottom + 1; ++z) {
            game_ram_bytes = original.ram.data();
            if (!call(&original.cpu, point, {{A6, table}, {A1, static_cast<uint32_t>(z)}})) return 2;
            game_ram_bytes = port.ram.data();
            port.cpu.r[A6] = table;
            port.cpu.r[A13] = object;
            wr_word(&port.cpu, object + eq::plyr::OBJ_ZPOSINT, z);
            calc_line_x(&port.cpu);
            if (port.cpu.r[A0] != original.cpu.r[A0]) {
                std::fprintf(stderr, "%s at Z=%d: original X=%u, C++ X=%u\n", name, z, original.cpu.r[A0], port.cpu.r[A0]);
                return 1;
            }
        }
        samples += bottom - top + 1;
    }
    std::printf("8 ring tables, %u in-range lookups and 16 outside the ends matched\n", samples);
    return 0;
}

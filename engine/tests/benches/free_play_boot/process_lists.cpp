#include "../machine_compare.h"
#include "game/mproc.h"
#include "xlat/eq.h"
#include <iterator>

int check_process_lists()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::mproc;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    const SymbolLookup symbol = [&](const char *name) { return port.symbol(name); };
    bind_process_lists({symbol, error});
    if (!error.empty()) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
    for (auto *m : {&original, &port}) {
        std::fill(m->ram.begin(), m->ram.end(), 0xa5);
        std::fill(std::begin(m->cpu.r), std::end(m->cpu.r), 0x12345678u);
        m->cpu.r[SP] = eq::sys::STCKST;
        gsp_set_st(&m->cpu, 0xf0000030u);
    }
    gsp_native_clear();
    game_ram_bytes = original.ram.data();
    if (!call(&original.cpu, original.symbol("process_init"))) return 2;
    auto &cpu = port.cpu;
    game_ram_bytes = port.ram.data();
    initialize_process_lists(&cpu);
    if (!machine_comparison::same(original, port, 4)) return 1; // reference return address

    cpu.r[A7] = symbol("attract_mode");
    for (bool special : {false, true}) {
        const auto count = special ? P::SNPROC : P::NPROC;
        const auto stride = special ? P::SPRCSIZ : P::PRCSIZ;
        const auto first = symbol(special ? "SPRCSTR" : "PRCSTR");
        const auto head = symbol(special ? "SFREE" : "FREE");
        for (unsigned i = 0; i < count; ++i) {
            cpu.r[A1] = i + 1;
            const bool ok = special ? create_special_process(&cpu) : create_process(&cpu);
            if (!ok || cpu.r[A0] != first + i * stride || rd_long(&cpu, cpu.r[A13]) != cpu.r[A0]) {
                std::fprintf(stderr, "%s process slot %u failed allocation\n", special ? "special" : "normal", i);
                return 1;
            }
        }
        if (rd_long(&cpu, head)) { std::fprintf(stderr, "process pool tail still linked\n"); return 1; }
    }
    std::printf("process startup matched; allocated %u normal and %u special tasks\n", P::NPROC, P::SNPROC);
    return 0;
}

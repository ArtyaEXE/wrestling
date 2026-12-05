#include "../machine_compare.h"
#include "game/lockup.h"
#include "xlat/eq.h"
#include <cstring>

namespace {
using namespace wwf;
using namespace game;

enum class Route { release, masked_irq, error_hook, replaced_vector, pending_irq, block_observer };

int observe_error(gsp_t *c)
{
    c->r[A3] = rd_long(c, c->r[SP] + 128);
    return 0;
}

int replacement(gsp_t *c)
{
    c->r[A3] = 0x1234;
    gsp_set_st(c, gsp_pop(c));
    c->pc = gsp_pop(c);
    return 1;
}
}

int check_lockup()
{
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto ram = original.ram;
    constexpr uint32_t vector = 0xffffffe0u - 29 * 32;
    unsigned cases = 0;
    for (const auto *label : {"__blk261#okx", "__blk480#ok", "__blk480#ok2"})
    for (const auto route : {Route::release, Route::masked_irq, Route::error_hook, Route::replaced_vector,
                             Route::pending_irq, Route::block_observer})
    for (auto status : {0x30u, 0xb0000830u, 0x60000410u, 0x80000028u}) {
        const bool direct = route == Route::release || route == Route::masked_irq;
        const bool pending = route == Route::pending_irq || route == Route::masked_irq;
        if (route != Route::masked_irq) status |= GSP_ST_IE;
        status |= GSP_ST_PBX;
        for (auto *m : {&original, &port}) {
            gsp_native_clear();
            m->ram = ram;
            game_ram_bytes = m->ram.data();
            auto &c = m->cpu;
            auto sym = [&](const char *name) { return m->symbol(name); };
            const SymbolLookup lookup = sym;
            const auto handlers = bind_lockup({lookup, error});
            const auto resume = sym(label);
            if (!resume || !error.empty()) return 2;
            const auto target = route == Route::replaced_vector ? sym("SUCIDE") : handlers.vector_target;
            std::memcpy(m->rom.data() + (vector - machine::kRomBase) / 8, &target, sizeof target);
            gsp_set_st(&c, status);
            for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = 0x45670000 + reg;
            c.r[SP] = eq::sys::STCKST;
            c.pc = resume - 16;
            c.io[0x11] = pending ? GSP_INT_X1 : 0;
            c.io[0x12] = GSP_INT_X1;
            if (route == Route::error_hook && !gsp_native_register(handlers.error_log, 1, observe_error, "observe LOCKUP"))
                return 2;
            if (route == Route::replaced_vector && !gsp_native_register_entry(target, replacement, "replacement vector"))
                return 2;
            unsigned blocks = 0;
            gsp_block_profile profile{nullptr, 0, &blocks,
                [](void *user, uint32_t) { ++*static_cast<unsigned *>(user); }, nullptr};
            if (route == Route::block_observer) c.block_profile = &profile;

            const auto traps = c.traps, dispatches = c.sync_dispatches;
            bool ok = true;
            if (m == &original) {
                // At the trap instruction, delivery clears IE. Stop exactly at the resumed instruction.
                gsp_trap(&c, 29, resume);
                ok = gsp_run_until(&c, c.pc, resume) != 0;
            } else {
                const bool completed = try_complete_lockup(&c, handlers, resume);
                if (completed != direct) return 1;
                ok = completed || run_legacy_lockup(&c, resume);
            }
            c.block_profile = nullptr;
            const auto expected_a3 = route == Route::error_hook ? resume :
                                     route == Route::replaced_vector ? 0x1234u : 0x45670003u;
            const bool used_dispatch = m == &original || !direct;
            if (!ok || c.traps != traps + 1 || (c.sync_dispatches != dispatches) != used_dispatch ||
                c.pc != resume || c.r[SP] != eq::sys::STCKST || c.r[A3] != expected_a3 ||
                gsp_get_st(&c) != status || !!gsp_irq_ready(&c) != (route == Route::pending_irq) ||
                (route == Route::block_observer && blocks == 0) || (!used_dispatch && m->ram != ram)) {
                std::fprintf(stderr, "LOCKUP route %u at %s in build %u\n", unsigned(route), label, m == &port);
                return 1;
            }
        }
        if (!machine_comparison::same(original, port)) return 1;
        ++cases;
    }
    std::printf("%u LOCKUP continuations matched, including a hook, a replacement vector and pending interrupts\n", cases);
    return 0;
}

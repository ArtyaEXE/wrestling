#include "game/mproc.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::mproc;

struct Tick {
    std::array<uint32_t, P::PRCSIZ / 32> slot;
    uint32_t active, y, image, random;
    bool operator==(const Tick &b) const {
        return slot == b.slot && active == b.active && y == b.y && image == b.image && random == b.random;
    }
};
}

int check_nested_sleep()
{
    using namespace wwf;
    using namespace game;
    std::vector<Tick> reference;
    for (bool save_cpp : {false, true}) {
        machine::Machine m;
        std::string error;
        if (!m.init("../../xlat", error)) return 2;
        if (save_cpp && !m.bind_process_pool(error)) return 2;
        auto sym = [&](const char *s) { return m.symbol(s); };
        const auto slot = sym("PRCSTR"), active = sym("ACTIVE"), object = sym("OBJSTR");
        const auto parent = sym("PROGRESS::DO_CROWD_FLASH.wake"), child = sym("PROGRESS::ANIM_CROWD.wake");
        const auto stack_top = slot + P::PRCSIZ;
        if (!slot || !active || !object || !parent || !child) return 2;
        auto &c = m.cpu;
        gsp_native_clear();
        if (save_cpp && !register_process_lifecycle(sym, error)) return 2;
        gsp_set_st(&c, 0x30);
        c.r[SP] = eq::sys::STCKST;
        c.r[A8] = object;
        c.r[A12] = stack_top;
        c.r[A13] = slot;
        wr_long(&c, active, slot);
        wr_word(&c, object + eq::display::OYPOS, 20);
        gsp_push(&c, kGspBack);
        // This parent executes the original JSRP. Its child sleeps before the first animation frame.
        if (!gsp_run_until(&c, parent, kGspBack)) return 2;
        if (rd_long(&c, slot + P::PWAKE) != child || rd_long(&c, slot + P::PSPTR) != stack_top - 32 ||
            rd_word(&c, object + eq::display::OYPOS) != 270) return 1;
        const char *file = save_cpp ? "mproc_nested_cpp.state" : "mproc_nested_original.state";
        if (!m.save_state(file)) return 2;
        for (bool load_cpp : {false, true}) {
            gsp_native_clear();
            if (!load_cpp) c.process_ram_base = 0;
            else if (!m.bind_process_pool(error)) return 2;
            if (!m.load_state(file) || (load_cpp && !register_process_lifecycle(sym, error))) return 2;
            std::vector<Tick> ticks;
            for (unsigned i = 0; i < 16; ++i) {
                c.r[A13] = active;
                gsp_push(&c, kGspBack);
                if (!gsp_run_until(&c, sym("prcd1"), kGspBack)) return 2;
                Tick tick{};
                for (unsigned j = 0; j < tick.slot.size(); ++j) tick.slot[j] = rd_long(&c, slot + j * 32);
                tick.active = rd_long(&c, active);
                tick.y = rd_word(&c, object + eq::display::OYPOS);
                tick.image = rd_long(&c, object + eq::display::OIMG);
                tick.random = rd_long(&c, sym("RAND"));
                ticks.push_back(tick);
                const auto wake = rd_long(&c, slot + P::PWAKE);
                if (wake == parent) break;
                if (wake != child || rd_long(&c, slot + P::PSPTR) != stack_top - 32) return 1;
            }
            if (ticks.size() < 2 || rd_long(&c, slot + P::PWAKE) != parent ||
                rd_long(&c, slot + P::PSPTR) != stack_top || ticks.back().y != 20) return 1;
            if (reference.empty()) reference = ticks;
            else if (ticks != reference) return 1;
        }
        std::remove(file);
    }
    std::printf("Nested crowd animation returned to its parent after %zu ticks in all four save/load combinations\n",
                reference.size());
    return 0;
}

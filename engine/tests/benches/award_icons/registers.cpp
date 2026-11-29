#include "../machine_compare.h"
#include "game/award_icons.h"
#include "xlat/eq.h"

int check_registers()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    for (auto *m : {&original, &port})
        if (!m->init("../../xlat", error) || !m->load_state("ladder.state")) return 2;
    const auto baseline = original.ram;
    unsigned cases = 0;
    for (auto entry : {"del_bonus_icons", "del_progress_icon", "decompress_string", "show_progress_bicons"}) {
        for (auto field : {0u, 16u, 48u}) for (unsigned side : {0u, 1u}) {
            for (auto *m : {&original, &port}) {
                m->ram = baseline;
                gsp_ram = m->ram.data();
                gsp_native_clear();
                auto &c = m->cpu;
                auto sym = [&](const char *name) { return m->symbol(name); };
                gsp_set_st(&c, 0xf0000030 | (field << 6));
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x83218321 + i;
                c.r[SP] = eq::sys::STCKST;
                c.r[A10] = side;
                c.r[A0] = c.r[A9] = sym("picon");
                // Three packed characters and a terminator. The delete lists are empty.
                wr_long(&c, c.r[A0], 1 | (31 << 6) | (63 << 12));
                for (auto list : {"p1bicon", "p2bicon"}) wr_long(&c, sym(list), 0);
                wr_long(&c, sym("progress_icons") + 32, 0);
                for (auto total : {"p1icon_total", "p2icon_total"}) wr_long(&c, sym(total), 0);
                if (m == &port && !register_award_dufus(sym, error)) return 2;
                const auto pc = sym(entry);
                if (!call(&c, pc)) return 1;
                if (m == &port && !gsp_native_find(pc)->calls) return 2;
            }
            if (!machine_comparison::same(original, port)) {
                std::fprintf(stderr, "%s field %u player %u ST %08x/%08x\n", entry, field, side,
                             gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u award register and status comparisons matched\n", cases);
    return 0;
}

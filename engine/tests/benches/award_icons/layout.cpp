#include "../machine_compare.h"
#include "game/award_icons.h"
#include "xlat/eq.h"

int check_layout()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto baseline = a.ram;
    unsigned cases = 0;
    for (auto entry : {"get_num_awards", "get_bonus_icons", "get_powerups", "adjust_text_position"}) {
        for (unsigned variant = 0; variant < 110; ++variant) {
            for (auto *m : {&a, &b}) {
                auto sym = [&](const char *name) { return m->symbol(name); };
                m->ram = baseline;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                auto &c = m->cpu;
                gsp_set_st(&c, variant & 1 ? 0xf0000030 : 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xbad800 + i;
                c.r[SP] = eq::sys::STCKST;
                const auto row = sym("bar_obj_ptr");
                c.r[A7] = sym("picon");
                c.r[A8] = variant & 1;
                c.r[A9] = row + 3 * 32;
                c.r[A1] = variant;
                c.r[A10] = sym("p1mtch_award");
                for (unsigned i = 0; i < eq::game::NUM_AWARDS; ++i)
                    gsp_wr(&c, c.r[A10] + i * 8, 8, i < variant % 33 ? 1 + i * 17 : 0);
                const auto sprite = sym("SPRCSTR");
                wr_long(&c, sprite + eq::display::OIMG, sym("BICON_100A"));
                const auto n = variant % 4;
                for (unsigned i = 0; i <= n; ++i) wr_long(&c, row + i * 32, i < n ? sprite : 0);
                wr_long(&c, sym("p1powerup_request"), variant * 0x91004513u);
                wr_long(&c, sym("p2powerup_request"), variant * 0x190357u);
                if (m == &b && !register_award_display_data(sym, error)) return 2;
                const auto address = sym(entry);
                if (!call(&c, address)) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(address)->calls) return 2;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "%s variant %u flags %08x/%08x\n", entry, variant,
                             gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u award layout and powerup comparisons matched\n", cases);
    return 0;
}

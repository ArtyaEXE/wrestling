#include "../machine_compare.h"
#include "game/award_icons.h"
#include "xlat/eq.h"

int check_totals()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, native;
    std::string error;
    for (auto *m : {&original, &native})
        if (!m->init("../../xlat", error) || !m->load_state("ladder.state")) return 2;
    const auto baseline = original.ram;
    unsigned cases = 0;
    const char *entries[] = {"rst_awards", "rst_winstreak_awards", "accumulate_awards",
        "adjust_perfects", "total_icons", "clear_icon_total", "is_it_a_really_quick_win",
        "give_award_if_opponent_is_human", "check_for_award_for_big_comeback",
        "arm_winstreak_award", "check_for_award_for_winstreak"};
    for (auto entry : entries) for (unsigned variant = 0; variant < 40; ++variant) {
        for (auto *m : {&original, &native}) {
            m->ram = baseline;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            auto sym = [&](const char *name) { return m->symbol(name); };
            auto &c = m->cpu;
            gsp_set_st(&c, (variant & 1 ? 0xf0000000 : 0) | 0x30);
            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x87654300 + i;
            c.r[SP] = eq::sys::STCKST;
            const auto wrestler = sym("SPRCSTR");
            c.r[A12] = wrestler + eq::mproc::PDATA;
            c.r[A10] = wrestler;
            c.r[A14] = sym("p1rnd_award");
            c.r[A8] = c.r[A2] = variant & 1;
            c.r[A1] = variant % 12;
            wr_word(&c, wrestler + eq::plyr::PLYR_SIDE, variant & 1 ? 1 : 0x100);
            wr_word(&c, wrestler + eq::plyr::PLYRNUM, (variant / 12) % 3);
            wr_word(&c, sym("PSTATUS"), variant % 4);
            wr_word(&c, sym("royal_rumble"), variant % 5 == 0);
            const auto clock = 65 + variant % 12;
            wr_long(&c, sym("match_time"), ((clock % 10) << 16) | (clock / 10));
            for (unsigned side = 0; side < 2; ++side) {
                wr_long(&c, sym("process_ptrs") + 32 * side, (variant & (2 << side)) ? wrestler : 0);
                wr_long(&c, sym("pwsarm") + 32 * side, (variant + side) % 3);
                wr_long(&c, sym("pcomeback") + 32 * side, (variant + side) % 3);
                const auto table = sym(side ? "p2mtch_award" : "p1mtch_award");
                const auto round = sym(side ? "p2rnd_award" : "p1rnd_award");
                wr_long(&c, sym(side ? "p2icon_total" : "p1icon_total"), 0xffffff80 + variant);
                for (unsigned i = 0; i < eq::game::NUM_AWARDS; ++i) {
                    gsp_wr(&c, table + 8 * i, 8, (i + variant) * 13);
                    gsp_wr(&c, round + 8 * i, 8, (i + variant) * 17);
                }
                gsp_wr(&c, round + 8 * eq::game::BLOCKS_AWD, 8, (variant + side) % 2);
                gsp_wr(&c, table + 8 * eq::game::PERFECT_AWD, 8, variant & (2 << side) ? 4 : 2);
                gsp_wr(&c, table + 8 * eq::game::BLOCKS_AWD, 8, (variant + side) % 7);
            }
            if (m == &native && !register_award_totals(sym, error)) return 2;
            const auto address = sym(entry);
            if (!call(&c, address)) return m == &original ? 2 : 1;
            if (m == &native && !gsp_native_find(address)->calls) return 2;
        }
        if (!machine_comparison::same(original, native)) {
            std::fprintf(stderr, "%s variant %u flags %08x/%08x\n", entry, variant,
                         gsp_get_st(&original.cpu), gsp_get_st(&native.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u award accounting comparisons matched\n", cases);
    return 0;
}

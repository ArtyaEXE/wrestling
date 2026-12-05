#include "../machine_compare.h"
#include "game/life_data_state.h"
#include "game/ladder_match.h"
#include "xlat/eq.h"

int check_timeout_winner()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace L = eq::lifebar_asm;
    struct Scenario {
        unsigned life[3], last_hit[3], dead_mask, special;
        int expected_slot;
        unsigned active = 7;
        unsigned clock = 0, pin_mask = 0;
    };
    const Scenario paths[] = {
        {{80, 60, 65}, {}, 0, 0, 0},       // Two versus one: average 70 beats 65.
        {{80, 40, 65}, {}, 0, 0, 2},       // The larger total still loses on average.
        {{60, 61, 60}, {0, 0, 9}, 0, 0, 2}, // Integer division ties; last hit decides.
        {{60, 60, 60}, {4, 9, 8}, 1, 0, 1},
        {{60, 60, 60}, {0, 9, 9}, 0, 0, 0}, // Same timestamp: first recorded side.
        {{60, 60, 60}, {}, 0, 0, -1},
        {{80, 40, 65}, {}, 4, 0, 0},      // No live winner on that side: first active.
        {{80, 60, 65}, {}, 0, 1, 2},      // Rumble and final ladder timeouts award the CPU.
        {{80, 60, 65}, {}, 0, 2, 2},
        {{0, 0, 0}, {}, 0, 0, -1, 0},     // Empty roster, both denominators zero.
        {{0, 0, 45}, {}, 0, 0, 2, 4},     // An empty team loses to a live opponent.
        {{0, 0, 0}, {0, 0, 9}, 0, 0, 2, 4}, // Zero health on both sides, last hit wins.
        {{80, 60, 65}, {}, 0, 0, 2, 7, 1},    // Clock still running, last living wrestler.
        {{80, 60, 65}, {}, 0, 0, 1, 7, 1, 6}, // Two pinners, first one wins.
        {{80, 60, 65}, {}, 2, 0, 2, 7, 1, 2}, // A dead wrestler's pin is skipped.
        {{80, 60, 65}, {}, 7, 0, 0, 7, 1},    // Everyone dead, first active wrestler.
        {{0, 0, 0}, {}, 0, 0, -1, 0, 1},      // Nobody entered.
    };
    machine::Machine original, port, direct;
    std::string error;
    for (auto *m : {&original, &port, &direct})
        if (!m->init("../../xlat", error) || !m->load_state("ladder.state")) return 2;
    const auto baseline = original.ram;
    unsigned cases = 0;
    for (const auto &path : paths) {
        for (auto *m : {&original, &port, &direct}) {
            m->ram = baseline;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            auto &c = m->cpu;
            auto sym = [&](const char *name) { return m->symbol(name); };
            gsp_set_st(&c, 0x30);
            c.r[SP] = eq::sys::STCKST;
            c.r[A13] = sym("SPRCSTR");
            wr_long(&c, sym("match_time"), path.clock);
            wr_word(&c, sym("royal_rumble"), path.special == 1);
            wr_word(&c, sym("belt_type"), path.special == 2);
            wr_long(&c, sym("CURRENT_LADDER"), sym("LADDER") + (eq::progress_asm::FINAL_BATTLE - 1) * 32);
            wr_word(&c, sym("p1rounds"), path.special ? 0 : 1);
            wr_word(&c, sym("p2rounds"), path.special ? 0 : 1);
            wr_word(&c, sym("match_winner"), 0);
            for (unsigned slot = 0; slot < eq::game::NUM_WRES; ++slot) {
                const auto wrestler = sym("SPRCSTR") + (slot + 1) * eq::mproc::SPRCSIZ;
                const bool active = slot < 3 && (path.active & (1u << slot));
                wr_long(&c, sym("process_ptrs") + slot * 32, active ? wrestler : 0);
                if (!active) continue;
                wr_word(&c, wrestler + P::PLYRNUM, slot);
                wr_word(&c, wrestler + P::PLYR_SIDE, slot == 2);
                wr_word(&c, wrestler + P::PLYRMODE, (path.dead_mask >> slot) & 1 ? P::MODE_DEAD : P::MODE_NORMAL);
                wr_word(&c, wrestler + P::STATUS_FLAGS, path.pin_mask & (1u << slot) ? 1u << P::B_DID_PIN : 0);
                wr_long(&c, wrestler + P::LAST_HIT_TIME, path.last_hit[slot]);
                wr_word(&c, sym("life_data") + slot * L::PLT_SIZE + L::PLT_LIFE, path.life[slot]);
            }
            if (m == &port) {
                bind_life_data({sym, error});
                if (!register_ladder_match(sym, error) || !register_lifebar_round_end(sym, error)) return 2;
            }
            if (m == &direct) {
                const Symbols symbols{sym,error};
                bind_life_data(symbols);
                bind_ladder_match(symbols);
                bind_round_result(symbols);
                if (!error.empty()) return 2;
                const auto result = life_data_state::choose_and_record_round(&c);
                if (result != (path.expected_slot < 0
                        ? std::nullopt : std::optional<uint32_t>{uint32_t(path.expected_slot)})) return 1;
                continue;
            }
            const auto pc = sym("set_winner");
            if (!call(&c, pc)) return 1;
            if (m == &port && !gsp_native_find(pc)->calls) return 2;
            const auto side = path.expected_slot < 0 ? 0u : path.expected_slot == 2 ? 2u : 1u;
            if (m == &original && (rd_word(&c, sym("match_winner")) != side ||
                (path.expected_slot < 0 ? c.r[A2] != UINT32_MAX : c.r[A3] != unsigned(path.expected_slot)))) {
                std::fprintf(stderr, "original timeout fixture %u returned %08x/%u\n", cases, c.r[A2], c.r[A3]);
                return 2;
            }
        }
        if (!machine_comparison::same(original, port) ||
            !machine_comparison::same(original,direct,256,UINT32_MAX,0)) {
            std::fprintf(stderr, "timeout case %u ST %08x/%08x\n", cases, gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u round winner comparisons matched through address and direct C++ entries\n", cases);
    return 0;
}

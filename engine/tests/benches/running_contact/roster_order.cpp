#include "../machine_compare.h"
#include "../process_pool.h"
#include "../sound_writes.h"
#include "game/lifebar.h"

namespace wwf::game {
bool register_hits(const SymbolLookup &, std::string &);
bool register_reactions(const SymbolLookup &, std::string &);
bool register_anim(const SymbolLookup &, std::string &);
}

int check_roster_order()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace N = eq::anim;
    namespace G = eq::game;
    namespace L = eq::lifebar_asm;
    machine::Machine original, candidate;
    std::string error;
    if (!original.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    if (!candidate.bind_process_pool(error) || !candidate.bind_roster(error) || !candidate.bind_fighter_motion(error))
        return 2;
    const auto blank = original.ram;
    enum Rule { simultaneous, smart, combo, pinned, pin_owner, zombie, dead_with_mate, rejected_run,
                status_already_set, all_filtered, run_keeps_scanning, grounded_run, waiting_for_hit, blocking,
                touches_edge, misses_edge };
    unsigned cases = 0;
    for (bool odd : {false, true})
    for (const auto rule : {simultaneous, smart, combo, pinned, pin_owner, zombie, dead_with_mate, rejected_run,
                            status_already_set, all_filtered, run_keeps_scanning, grounded_run, waiting_for_hit, blocking,
                            touches_edge, misses_edge}) {
        sound_bench::Output emitted[2];
        for (auto *m : {&original, &candidate}) {
            const bool port = m == &candidate;
            auto &c = m->cpu;
            m->ram = blank;
            m->restore_process_pool();
            m->restore_roster();
            m->restore_fighter_motion();
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            gsp_set_st(&c, 0x30);
            for (auto &reg : c.r) reg = 0;
            c.r[SP] = eq::sys::STCKST;
            const auto sym = [&](const char *name) { return m->symbol(name); };
            const auto pool = sym("SPRCSTR"), roster = sym("process_ptrs");
            const auto fighter = [&](unsigned slot) { return pool + slot * eq::mproc::SPRCSIZ; };
            constexpr auto last = G::NUM_WRES - 1;
            const auto preferred = fighter(odd ? last : 0);
            const auto first = fighter(2), second = fighter(4);
            process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
            for (unsigned slot : {0u, 2u, 4u, last}) {
                const bool attacking = slot == 0 || slot == last;
                const auto who = fighter(slot);
                wr_long(&c, roster + 32 * slot, who);
                wr_word(&c, who + P::PLYRNUM, slot);
                wr_word(&c, who + P::PLYR_SIDE, !attacking);
                wr_word(&c, who + P::WRESTLERNUM, 2);
                wr_word(&c, who + P::ANIMODE, attacking ? N::MODE_CHECKHIT | N::MODE_NOCOLLIS : 0);
                wr_word(&c, who + P::PLYRMODE, P::MODE_NORMAL);
                const bool running = rule == rejected_run || rule == run_keeps_scanning || rule == grounded_run;
                wr_word(&c, who + P::ATTACK_MODE, running ? P::AMODE_RUN : P::AMODE_GRABHOLD);
                wr_word(&c, who + P::OBJ_ATTWIDTH, 12);
                wr_word(&c, who + P::OBJ_ATTHEIGHT, 10);
                wr_word(&c, who + P::OBJ_ATTDEPTH, 10);
                wr_word(&c, who + P::OBJ_COLLX2, 10);
                wr_word(&c, who + P::OBJ_COLLY2, 10);
                wr_word(&c, who + P::OBJ_COLLZ2, 10);
                wr_word(&c, sym("life_data") + L::PLT_SIZE * slot + L::PLT_LIFE, L::LIFE_MAX);
            }
            wr_word(&c, sym("round_tickcount"), odd);
            wr_long(&c, sym("PCNT"), 0x10096);
            wr_long(&c, sym("speed_adjustment"), 1u << 16);
            switch (rule) {
            case smart:
                wr_word(&c, preferred + P::STATUS_FLAGS, 1u << P::B_SMART_ATTACK);
                wr_long(&c, preferred + P::SMART_TARGET, second);
                break;
            case combo:
                wr_word(&c, preferred + P::COMBO_COUNT, 1);
                wr_long(&c, preferred + P::WHOIHIT, second);
                break;
            case pin_owner:
                wr_word(&c, preferred + P::STATUS_FLAGS, 1u << P::B_DID_PIN);
                [[fallthrough]];
            case pinned: wr_word(&c, first + P::STATUS_FLAGS, 1u << P::B_PINNED); break;
            case zombie: wr_word(&c, first + P::STATUS_FLAGS, 1u << P::B_ZOMBIE); break;
            case dead_with_mate: wr_word(&c, first + P::PLYRMODE, P::MODE_DEAD); break;
            case rejected_run: wr_word(&c, first + P::OBJ_ZPOSINT, 8); break;
            case grounded_run: wr_word(&c, first + P::PLYRMODE, P::MODE_ONGROUND); break;
            case waiting_for_hit:
                wr_word(&c, preferred + P::ANIMODE, N::MODE_CHECKHIT | N::MODE_NOCOLLIS | N::MODE_WAITHITOPP);
                wr_word(&c, preferred + P::ANICNT, 5);
                wr_word(&c, preferred + P::ANICNT2, 7);
                break;
            case blocking: wr_word(&c, first + P::PLYRMODE, P::MODE_BLOCK); break;
            case status_already_set:
                wr_word(&c, preferred + P::ANIMODE, N::MODE_CHECKHIT | N::MODE_NOCOLLIS | N::MODE_STATUS);
                wr_word(&c, first + P::ANIMODE, N::MODE_NOCOLLIS);
                break;
            case all_filtered:
                wr_word(&c, first + P::INRING, 1);
                wr_word(&c, second + P::INRING, 1);
                break;
            case touches_edge:
            case misses_edge:
                wr_word(&c, first + P::OBJ_COLLX1, uint16_t(-10));
                wr_word(&c, first + P::OBJ_COLLX2, rule == touches_edge ? 0 : uint16_t(-1));
                break;
            case simultaneous:
            case run_keeps_scanning: break;
            }
            emitted[port].attach(*m);
            sound_bench::prepare(*m);
            if (port && (!register_hits(sym, error) || !register_reactions(sym, error) ||
                         !register_anim(sym, error) || !register_life_data(sym, error))) return 2;
            const auto instructions = c.executed, calls = c.sync_calls;
            if (!call(&c, sym("check_collisions"))) {
                std::fprintf(stderr, "roster rule %u odd %d, candidate %d stopped\n", unsigned(rule), odd, port);
                return port ? 1 : 2;
            }
            const auto other_attacker = fighter(odd ? 0 : last);
            const bool run_continues = rule == run_keeps_scanning;
            const bool first_hit = rule == simultaneous || rule == pin_owner || run_continues ||
                rule == grounded_run || rule == waiting_for_hit || rule == blocking || rule == touches_edge;
            const bool second_hit = rule == smart || rule == combo || rule == pinned ||
                rule == zombie || rule == dead_with_mate || run_continues || rule == misses_edge;
            const auto owner = run_continues ? other_attacker : preferred;
            const auto match = [&](uint32_t who, bool hit) { return rd_long(&c, who + P::WHOHITME) == (hit ? owner : 0); };
            const auto marked = [&](uint32_t who) { return (rd_word(&c, who + P::ANIMODE) & N::MODE_STATUS) != 0; };
            const bool first_contact = first_hit || rule == rejected_run;
            const bool animation_released = !(rd_word(&c, preferred + P::ANIMODE) & N::MODE_WAITHITOPP) &&
                !rd_word(&c, preferred + P::ANICNT) && !rd_word(&c, preferred + P::ANICNT2);
            constexpr auto left_up = G::MOVE_LEFT | G::MOVE_UP;
            if (!match(first, first_hit) || !match(second, second_hit) ||
                marked(preferred) != (rule != all_filtered && !run_continues) || marked(other_attacker) ||
                rd_word(&c, first + P::PLYR_HIT_SIDE) != (first_contact ? left_up : 0) ||
                rd_word(&c, second + P::PLYR_HIT_SIDE) != (second_hit ? left_up : 0) ||
                rd_word(&c, preferred + P::HITBLOCKER) != unsigned(rule == blocking) ||
                (rule == waiting_for_hit && !animation_released)) {
                std::fprintf(stderr, "roster rule %u odd %d, candidate %d chose unexpected contact: owners %08x/%08x "
                             "(preferred %08x), marks %d/%d, sides %04x/%04x\n", unsigned(rule), odd, port,
                             rd_long(&c, first + P::WHOHITME), rd_long(&c, second + P::WHOHITME), preferred,
                             marked(preferred), marked(other_attacker),
                             rd_word(&c, first + P::PLYR_HIT_SIDE), rd_word(&c, second + P::PLYR_HIT_SIDE));
                return port ? 1 : 2;
            }
            if (port && (c.executed != instructions || c.sync_calls != calls + 1)) {
                std::fprintf(stderr, "roster rule %u odd %d entered the virtual CPU\n", unsigned(rule), odd);
                return 1;
            }
        }
        constexpr auto cursors = (1u << A0) | (1u << A4) | (1u << A5) | (1u << A10) | (1u << A13) | (1u << SP);
        if (!machine_comparison::same(original, candidate, 256, ~cursors, 0) || emitted[0].writes != emitted[1].writes) {
            std::fprintf(stderr, "roster rule %u odd %d differs from original RAM, cursor or sound\n", unsigned(rule), odd);
            return 1;
        }
        ++cases;
    }
    std::printf("%u wrestler contact order cases matched original without candidate CPU execution\n", cases);
    return 0;
}

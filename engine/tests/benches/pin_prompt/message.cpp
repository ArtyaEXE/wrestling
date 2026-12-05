#include "../machine_compare.h"
#include "../process_pool.h"
#include <vector>

namespace wwf::game {
bool register_pin_prompt(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
enum class Team { ready, double_pin, empty, no_human, human_outside, human_dead, loser_outside,
                  loser_alive, zombie, no_loser, rumble, last_rumble, eight, earlier_ladder, duplicate };
uint32_t next;
int paused(gsp_t *c) { next = gsp_pop(c); c->pc = kGspBack; return 1; }
int ended(gsp_t *c) { next = 0; c->pc = kGspBack; return 1; }

bool prepare(machine::Machine &m, Team condition, unsigned side)
{
    if (!m.load_state("ladder.state")) return false;
    game_ram_bytes = m.ram.data();
    auto sym = [&](const char *name){ return m.symbol(name); };
    auto &c = m.cpu;
    c.st_rest &= ~GSP_ST_IE;
    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
    c.r[A12] = c.r[SP] - 0x3000;
    c.r[A9] = 1 - side;
    wr_word(&c, sym("p1pins"), 0xffff);
    wr_word(&c, sym("p2pins"), 12);
    wr_word(&c, sym("royal_rumble"), condition == Team::rumble || condition == Team::last_rumble);
    wr_word(&c, sym("belt_type"), condition == Team::eight || condition == Team::earlier_ladder);
    wr_long(&c, sym("CURRENT_LADDER"), sym("LADDER") + (condition == Team::earlier_ladder ? 5 : 6)*32);
    wr_word(&c, sym("wrestler_count"), condition != Team::last_rumble);
    const auto table = sym("process_ptrs"), wrestlers = sym("SPRCSTR");
    for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) wr_long(&c, table + 32*i, 0);
    if (condition == Team::empty) return true;
    auto put = [&](unsigned slot, unsigned team, unsigned mode, unsigned outside, uint32_t status){
        auto p = wrestlers + slot*eq::mproc::SPRCSIZ;
        wr_long(&c, table + 32*slot, p);
        wr_word(&c, p + P::PLYR_SIDE, team);
        wr_word(&c, p + P::PLYRMODE, mode);
        wr_word(&c, p + P::INRING, outside);
        wr_long(&c, p + P::STATUS_FLAGS, status);
    };
    put(condition == Team::no_human ? 2 : side, side, condition == Team::human_dead ? P::MODE_DEAD : P::MODE_NORMAL,
        condition == Team::human_outside, 0);
    if (condition != Team::no_loser) put(eq::game::NUM_WRES-1, 1-side, P::MODE_DEAD, condition == Team::loser_outside, 0);
    if (condition == Team::double_pin || condition == Team::loser_alive || condition == Team::zombie)
        put(3, 1-side, condition == Team::loser_alive ? P::MODE_NORMAL : P::MODE_DEAD, 0,
            condition == Team::zombie ? 1u << P::B_ZOMBIE : 0);
    if (condition == Team::duplicate) {
        const auto child = rd_long(&c, sym("FREE"));
        wr_long(&c, sym("FREE"), rd_long(&c, child));
        wr_long(&c, sym("ACTIVE"), child);
        wr_long(&c, child, 0);
        wr_word(&c, child + eq::mproc::PROCID, eq::game::PINHIM_ANIM_PID);
    }
    return true;
}
} // namespace

int check_message()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (auto team : {Team::ready,Team::double_pin,Team::empty,Team::no_human,Team::human_outside,Team::human_dead,
         Team::loser_outside,Team::loser_alive,Team::zombie,Team::no_loser,Team::rumble,Team::last_rumble,
         Team::eight,Team::earlier_ladder,Team::duplicate}) for (unsigned side : {0u,1u})
        for (int edge : {0,-108,-107,500,501}) {
        if (edge && (team != Team::ready || (edge > 0) != bool(side))) continue;
        std::vector<int> bytes[2];
        for (auto *m : {&a,&b}) {
            if (!prepare(*m, team, side)) return 2;
            m->user = &bytes[m == &b];
            m->sound_byte = [](void *ptr,int byte){ static_cast<std::vector<int> *>(ptr)->push_back(byte); };
        }
        auto entry = a.symbol("pin_prompt");
        unsigned step = 0;
        bool moved_to_edge = false;
        for (; entry && step < 80; ++step) {
            uint32_t expected = 0;
            for (auto *m : {&a,&b}) {
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *name){ return m->symbol(name); };
                auto &c = m->cpu;
                if ((m == &b && !register_pin_prompt(sym, error)) ||
                    !gsp_native_register(sym("PRCSLP"), 1, paused, "pause") ||
                    !gsp_native_register(sym("SUCIDE"), 1, ended, "finished")) return 2;
                if (edge && !moved_to_edge && entry == sym("AWARD::__blk325.zout.wake")) {
                    wr_word(&c, rd_long(&c, sym("pin_objects")) + eq::display::OXPOS, edge);
                    if (m == &b) moved_to_edge = true;
                }
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &a) expected = next;
                else if (next != expected || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
            }
            if (!machine_comparison::same(a,b) || bytes[0] != bytes[1]) {
                std::fprintf(stderr,"pin prompt team %d side %u tick %u status %08x/%08x\n", int(team),side,step,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            entry = expected;
        }
        const bool eligible = team == Team::ready || team == Team::double_pin || team == Team::last_rumble || team == Team::earlier_ladder;
        if (entry || (step > 1) != eligible || (edge && !moved_to_edge)) return 2;
    }
    return 0;
}

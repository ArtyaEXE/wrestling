#include "../machine_compare.h"
#include "../process_pool.h"
#include "../sound_writes.h"
#include "game/wrestler_hit.h"

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace L = eq::lifebar_asm;
struct Observation {
    unsigned cleanups = 0, turnbuckles = 0, punches = 0;
    bool links_valid = true;
    bool separate_after_contact = false;
    uint32_t pending = 0;
};
Observation *obs;
uint32_t cleanup, turnbuckle, punch, damage;
}

// The same translated routines run on both machines. Inspect links before cleanup
// touches the victim, and inspect pending damage before the reaction can cancel it.
extern "C" void gsp_trace_insn(gsp_t *c, uint32_t pc)
{
    if (pc != cleanup && pc != turnbuckle && pc != punch) return;
    const auto attacker = c->r[A10], victim = c->r[A13];
    obs->links_valid &= rd_long(c, attacker + P::WHOIHIT) == victim && rd_long(c, victim + P::WHOHITME) == attacker;
    if (pc == cleanup) {
        ++obs->cleanups;
        // Force the second distance check, inside the real hit_run reaction, to reject.
        if (obs->separate_after_contact) wr_word(c, victim + P::OBJ_ZPOSINT, 6);
    } else {
        if (pc == turnbuckle) ++obs->turnbuckles;
        else ++obs->punches;
        obs->pending = rd_word(c, damage);
    }
}

int check_resolution()
{
    machine::Machine original, candidate;
    std::string error;
    if (!original.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name){ return original.symbol(name); };
    cleanup = sym("hit_stuff"); turnbuckle = sym("hit_ontbukl"); punch = sym("hit_punch");
    damage = sym("hit_damage_pending");
    const auto initial = original.ram;
    enum Trial { normal, run_hit, run_miss, guard, stomp, elbow, corner, puppet, puppet2, head_grab, hitcheck,
                 recent_50, recent_51, special, expired, large_special, ordinary_risk, taunt, already_hit,
                 no_life_run, separate_after_contact, count };
    unsigned cases = 0;
    for (unsigned side : {0u, 1u}) for (unsigned id : {0u, 2u, 3u, 8u}) for (int t = 0; t < count; ++t) {
        Observation observations[2];
        sound_bench::Output sound[2];
        for (auto *m : {&original, &candidate}) {
            const unsigned port = m == &candidate;
            auto &c = m->cpu;
            m->ram = initial;
            gsp_ram = m->ram.data();
            gsp_native_clear();
            gsp_set_st(&c, 0x30);
            for (auto &r : c.r) r = 0;
            process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
            const auto attacker = sym("SPRCSTR") + side * eq::mproc::SPRCSIZ;
            const auto victim = sym("SPRCSTR") + (1 - side) * eq::mproc::SPRCSIZ;
            c.r[A10] = attacker; c.r[A13] = victim; c.r[SP] = eq::sys::STCKST;
            for (unsigned player : {side, 1-side}) {
                const auto w = player == side ? attacker : victim;
                wr_long(&c, sym("process_ptrs") + player * 32, w);
                wr_word(&c, w + P::PLYRNUM, player);
                wr_word(&c, w + P::PLYR_SIDE, player);
                wr_word(&c, w + P::WRESTLERNUM, player == side ? id : 2);
                wr_word(&c, sym("life_data") + L::PLT_SIZE * player + L::PLT_LIFE, L::LIFE_MAX);
            }
            wr_long(&c, sym("speed_adjustment"), 1u << 16);
            const auto clock = 0x10000u + 150;
            wr_long(&c, sym("PCNT"), clock);
            wr_word(&c, victim + P::MOVE_DIR, eq::game::MOVE_UP);
            if (t == no_life_run) wr_word(&c, sym("life_data") + L::PLT_SIZE * (1-side) + L::PLT_LIFE, 0);
            wr_word(&c, sym("any_hits"), t == already_hit);
            wr_long(&c, attacker + P::WHOIHIT, attacker);
            wr_long(&c, victim + P::WHOHITME, victim);
            wr_word(&c, victim + P::RISK, 17);
            uint32_t attack = P::AMODE_PUNCH, mode = P::MODE_NORMAL;
            unsigned risk = 0, next_damage = 0, last_damage = 0, separation = 0;
            switch (t) {
            case run_miss: separation = 6; [[fallthrough]];
            case run_hit: case no_life_run: case separate_after_contact: attack = P::AMODE_RUN; break;
            case guard: mode = P::MODE_BLOCK; break;
            case stomp: mode = P::MODE_BLOCK; attack = P::AMODE_BSTOMP; break;
            case elbow: mode = P::MODE_BLOCK; attack = P::AMODE_BLBOWDROP; break;
            case corner: mode = P::MODE_ONTURNBKL; break;
            case puppet: mode = P::MODE_ONTURNBKL; attack = P::AMODE_PUPPET; break;
            case puppet2: mode = P::MODE_ONTURNBKL; attack = P::AMODE_PUPPET2; break;
            case head_grab: mode = P::MODE_ONTURNBKL; attack = P::AMODE_PUPPET_HDGRAB; break;
            case hitcheck: mode = P::MODE_ONTURNBKL; attack = P::AMODE_HITCHECK; next_damage = 1; risk = 9; break;
            case recent_50: last_damage = 100; break;
            case recent_51: last_damage = 99; break;
            case special: case expired: next_damage = 1; break;
            case large_special: next_damage = 100; break;
            case ordinary_risk: risk = 9; break;
            case taunt: risk = 0x8100; break;
            }
            wr_word(&c, attacker + P::RISK, risk);
            wr_word(&c, attacker + P::ATTACK_MODE, attack);
            wr_word(&c, victim + P::PLYRMODE, mode);
            wr_word(&c, victim + P::OBJ_ZPOSINT, separation);
            wr_word(&c, victim + P::LAST_DAMAGE, last_damage);
            wr_word(&c, attacker + P::NEXT_DAMAGE, next_damage);
            wr_long(&c, attacker + P::SPECIAL_DAMAGE_TIME, t == expired ? clock - 1 : clock);
            sound[port].attach(*m);
            sound_bench::prepare(*m);
            obs = &observations[port];
            obs->separate_after_contact = t == separate_after_contact;
            const auto entry = sym("wrestler_hit");
            if (port && !register_wrestler_hit(sym, error)) { std::fprintf(stderr,"%s\n",error.c_str()); return 2; }
            if (!call(&c, entry) || (port && !gsp_native_find(entry)->calls)) {
                std::fprintf(stderr,"wrestler_hit stopped, trial %d pc %08x\n", t, c.pc);
                return port ? 1 : 2;
            }
            if (!port) {
                const bool rejected = t == run_miss;
                if (!obs->links_valid || obs->cleanups != unsigned(!rejected) || obs->turnbuckles != unsigned(t == corner) ||
                    (rejected && (rd_long(&c, attacker + P::WHOIHIT) != attacker || rd_long(&c, victim + P::WHOHITME) != victim)) ||
                    (!rejected && rd_long(&c, attacker + P::LAST_HIT_TIME) != clock) ||
                    (t == separate_after_contact && rd_word(&c, victim + P::MOVE_DIR) != eq::game::MOVE_UP)) {
                    std::fprintf(stderr,"reference side %u id %u trial %d: cleanup %u corner %u links %d\n",
                                 side,id,t,obs->cleanups,obs->turnbuckles,obs->links_valid); return 2;
                }
            }
        }
        const auto &a = observations[0], &b = observations[1];
        if (!b.links_valid || a.cleanups != b.cleanups || a.turnbuckles != b.turnbuckles || a.punches != b.punches ||
            a.pending != b.pending || !machine_comparison::same(original,candidate) || sound[0].writes != sound[1].writes) {
            std::fprintf(stderr,"wrestler_hit mismatch side %u id %u trial %d pending %08x/%08x\n", side,id,t,a.pending,b.pending);
            return 1;
        }
        ++cases;
    }
    std::printf("%u wrestler hit resolutions matched through cleanup, reaction and health\n", cases);
    return 0;
}

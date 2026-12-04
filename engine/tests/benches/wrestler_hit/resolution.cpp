#include "../machine_compare.h"
#include "../process_pool.h"
#include "../sound_writes.h"
#include "game/reactions.h"
#include "game/wrestler_hit.h"
#include "game/lifebar.h"

namespace wwf::game { bool register_anim(const SymbolLookup &, std::string &); }

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace L = eq::lifebar_asm;
struct Observation {
    // the original's REACT1 only (the candidate's cleanup and reactions are C++)
    unsigned cleanups = 0, turnbuckles = 0, punches = 0, recoveries = 0;
    // Ditch is observed on both machines. The reference also reports the first collision disable.
    unsigned ditches = 0, reaction_ends = 0;
    bool links_valid = true;
    bool separate_after_contact = false;
    uint32_t pending = 0;
};
Observation *obs;
uint32_t cleanup, turnbuckle, punch, ditch, collis_off, damage, getup;
}

// The reference exposes its reaction entries through the instruction trace. The candidate's
// direct C++ collision disable is observable in the attacker's MODE_CHECKHIT bit.
extern "C" void gsp_trace_insn(gsp_t *c, uint32_t pc)
{
    if (pc == getup) { ++obs->recoveries; return; }
    if (pc != cleanup && pc != turnbuckle && pc != punch && pc != ditch && pc != collis_off) return;
    const auto attacker = c->r[A10], victim = c->r[A13];
    obs->links_valid &= rd_long(c, attacker + P::WHOIHIT) == victim && rd_long(c, victim + P::WHOHITME) == attacker;
    if (pc == cleanup) ++obs->cleanups;
    else if (pc == turnbuckle) ++obs->turnbuckles;
    else if (pc == punch) ++obs->punches;
    else if (pc == ditch) {
        ++obs->ditches;
        // Force the second distance check, inside the hit_run reaction, to reject.
        if (obs->separate_after_contact) wr_word(c, victim + P::OBJ_ZPOSINT, 6);
    } else if (!obs->reaction_ends++)
        obs->pending = rd_word(c, damage);
}

int check_resolution()
{
    machine::Machine original, candidate;
    std::string error;
    if (!original.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name){ return original.symbol(name); };
    gsp_native_clear();
    const auto table = sym("__blk256#hit_table");
    if (!table || !register_reactions(sym, error)) return 2;
    for (uint32_t mode = 0; mode <= P::AMODE_NAPALM; ++mode) {
        const auto address = rd_long(&original.cpu, table + 32 * mode);
        if (strike_reaction_address(mode) == address && gsp_native_find(address)) continue;
        std::fprintf(stderr, "attack mode %u has reaction %08x, original slot is %08x\n",
                     mode, strike_reaction_address(mode), address);
        return 1;
    }
    for (uint32_t invalid : {P::AMODE_NAPALM + 1, UINT32_MAX}) {
        auto cpu = candidate.cpu;
        StrikeEffects effects{7, 11};
        if (react_dispatch(&cpu, invalid, effects) || !cpu.stop || cpu.sync_calls != candidate.cpu.sync_calls ||
            effects.damage != 7 || effects.movement != 11) return 1;
    }
    // Test the linked C++ resolver with every corresponding ROM slot erased on the candidate only.
    const auto rom_offset = (table - machine::kRomBase) / 8;
    constexpr auto table_bytes = 4 * (P::AMODE_NAPALM + 1);
    if (rom_offset + table_bytes > candidate.rom.size()) return 2;
    std::fill_n(candidate.rom.begin() + rom_offset, table_bytes, 0);
    std::printf("%u reaction addresses match the original table, two out-of-range modes rejected\n", P::AMODE_NAPALM + 1);
    cleanup = sym("hit_stuff"); turnbuckle = sym("hit_ontbukl"); punch = sym("hit_punch");
    ditch = sym("ditch_getup_meter"); collis_off = sym("wres_collis_off");
    damage = sym("hit_damage_pending");
    getup = sym("set_getup_time");
    const auto initial = original.ram;
    enum Trial { normal, run_hit, run_miss, guard, stomp, elbow, corner, puppet, puppet2, head_grab, hitcheck,
                 recent_50, recent_51, special, expired, large_special, ordinary_risk, taunt, already_hit,
                 no_life_run, separate_after_contact, flykick, fifth, sixth, sixth_combo, airborne,
                 ignored_elbow, ignored_stomp, last_point_push, last_point_gutpush,
                 fire_punch_alias, stomp_alias, second_stomp_alias, grab_hold_alias, grab_fling_alias, high_attack_cases };
    // The recovery table ends at 47. The optional long for attack 53, 54 or 55
    // would be non-code. Exercise the actual hit dispatch and observe the GETUP entry.
    const uint32_t high_attacks[] = {P::AMODE_PUPPET_NOFLAIL, P::AMODE_PUPPET_TOSS, P::AMODE_NAPALM};
    const uint32_t victim_modes[] = {P::MODE_NORMAL, P::MODE_BLOCK, P::MODE_ONTURNBKL, P::MODE_ONGROUND, P::MODE_DEAD};
    constexpr int mode_count = sizeof(victim_modes) / sizeof(victim_modes[0]);
    constexpr int count = high_attack_cases + mode_count * (sizeof(high_attacks) / sizeof(high_attacks[0]));
    unsigned cases = 0;
    for (bool direct : {false, true})
    for (unsigned side : {0u, 1u}) for (unsigned id : {0u, 2u, 3u, 8u}) for (int t = 0; t < count; ++t) {
        Observation observations[2];
        sound_bench::Output sound[2];
        for (auto *m : {&original, &candidate}) {
            const unsigned port = m == &candidate;
            auto &c = m->cpu;
            c.running_slice = GSP_SYNC_CALL;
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
            case run_hit: case no_life_run: attack = P::AMODE_RUN; break;
            // a running victim: the cleanup ditches his getup meter (none here), where the bench moves him away
            case separate_after_contact: attack = P::AMODE_RUN; mode = P::MODE_RUNNING; break;
            case flykick: attack = P::AMODE_FLYKICK; break;
            case fifth: case sixth: case sixth_combo: case airborne:
                wr_word(&c, victim + P::CONSECUTIVE_HITS, t == fifth ? 4 : 5);
                wr_word(&c, victim + P::OBJ_YPOSINT, t == airborne ? 20 : 19);
                wr_word(&c, attacker + P::COMBO_COUNT, t == sixth_combo ? 1 : 0);
                break;
            case guard: mode = P::MODE_BLOCK; break;
            case stomp: mode = P::MODE_BLOCK; attack = P::AMODE_BSTOMP; break;
            case elbow: mode = P::MODE_BLOCK; attack = P::AMODE_BLBOWDROP; break;
            case ignored_elbow: attack = P::AMODE_LBOWDROP; break;
            case ignored_stomp: attack = P::AMODE_BUTTSTOMP; break;
            case fire_punch_alias: attack = P::AMODE_FIRE_PUNCH; break;
            case stomp_alias: attack = P::AMODE_STOMP; break;
            case second_stomp_alias: attack = P::AMODE_STOMP2; break;
            case grab_hold_alias: attack = P::AMODE_GRABHOLD; break;
            case grab_fling_alias: attack = P::AMODE_GRABFLING; break;
            case last_point_push: case last_point_gutpush:
                attack = t == last_point_push ? P::AMODE_PUSH : P::AMODE_GUTPUSH;
                wr_word(&c, sym("life_data") + L::PLT_SIZE * (1-side) + L::PLT_LIFE, 1);
                break;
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
            wr_word(&c, attacker + P::ANIMODE, eq::anim::MODE_CHECKHIT);
            wr_word(&c, attacker + P::RISK, risk);
            if (t >= high_attack_cases) {
                attack = high_attacks[(t - high_attack_cases) / mode_count];
                mode = victim_modes[(t - high_attack_cases) % mode_count];
            }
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
            if (port && (!register_wrestler_hit(sym, error) || !register_anim(sym, error) ||
                         !register_life_data(sym, error) || !register_reactions(sym, error))) {
                std::fprintf(stderr,"%s\n",error.c_str()); return 2;
            }
            gsp_block_profile meter_entry{};
            if (port) {
                meter_entry.start = ditch;
                meter_entry.user = &c;
                meter_entry.started = [](void *user) { gsp_trace_insn(static_cast<gsp_t *>(user), ditch); };
                c.block_profile = &meter_entry;
            }
            bool completed;
            if (port && direct) {
                c.running_slice = GSP_DIRECT_TASK;
                c.r[A10] = c.r[A13] = 0;
                gsp_push(&c, kGspBack);
                completed = resolve_wrestler_strike(&c, {attacker, victim}) && !c.stop;
                if (completed) completed = returns(&c) && c.pc == kGspBack;
                c.running_slice = GSP_SYNC_CALL;
            } else {
                completed = call(&c, entry) && (!port || gsp_native_find(entry)->calls);
            }
            if (!completed) {
                std::fprintf(stderr,"wrestler_hit stopped, direct %d trial %d pc %08x\n", direct, t, c.pc);
                return port ? 1 : 2;
            }
            c.block_profile = nullptr;
            if (t >= fifth && t <= airborne) {
                const unsigned expected = t == fifth || t == airborne ? 5 : 0;
                if (rd_word(&c, victim + P::CONSECUTIVE_HITS) != expected || (!port && !obs->punches)) {
                    std::fprintf(stderr, "punch reaction not exercised, trial %d side %u wrestler %u\n", t, side, id);
                    return 1;
                }
            }
            if (port) {
                const auto &reference = observations[0];
                const bool disabled = (rd_word(&c, attacker + P::ANIMODE) & eq::anim::MODE_CHECKHIT) == 0;
                if (reference.reaction_ends && (!disabled || rd_word(&c, damage) != reference.pending ||
                    rd_long(&c, attacker + P::WHOIHIT) != victim || rd_long(&c, victim + P::WHOHITME) != attacker)) {
                    std::fprintf(stderr, "reaction effects differ, side %u id %u trial %d\n", side, id, t);
                    return 1;
                }
            } else {
                const bool rejected = t == run_miss;
                if (t == flykick && !obs->recoveries) {
                    std::fprintf(stderr, "flykick positive control missed GETUP (side %u, id %u)\n", side, id);
                    return 1;
                }
                if (t >= high_attack_cases && obs->recoveries) {
                    std::fprintf(stderr, "attack %u, victim mode %u entered GETUP\n", attack, mode);
                    return 1;
                }
                if (!obs->links_valid || obs->cleanups != unsigned(!rejected) || obs->turnbuckles != unsigned(t == corner || (t >= high_attack_cases && mode == P::MODE_ONTURNBKL)) ||
                    obs->ditches != unsigned(t == separate_after_contact) ||
                    (rejected && (rd_long(&c, attacker + P::WHOIHIT) != attacker || rd_long(&c, victim + P::WHOHITME) != victim)) ||
                    (!rejected && rd_long(&c, attacker + P::LAST_HIT_TIME) != clock) ||
                    (t == separate_after_contact && rd_word(&c, victim + P::MOVE_DIR) != eq::game::MOVE_UP)) {
                    std::fprintf(stderr,"reference side %u id %u trial %d: cleanup %u corner %u links %d\n",
                                 side,id,t,obs->cleanups,obs->turnbuckles,obs->links_valid); return 2;
                }
            }
        }
        const auto &a = observations[0], &b = observations[1];
        // Direct process creation skips the allocator's wake and saved stack registers.
        const auto scratch = direct ? ((1u << A7) | (1u << B0)) : 0;
        if (!b.links_valid || a.ditches != b.ditches || !machine_comparison::same(original, candidate, 256, scratch) ||
            sound[0].writes != sound[1].writes) {
            std::fprintf(stderr,"wrestler_hit mismatch direct %d side %u id %u trial %d: ST %08x/%08x, links %d, ditches %u/%u, sounds %zu/%zu, clock %u/%u\n",
                         direct, side, id, t, gsp_get_st(&original.cpu), gsp_get_st(&candidate.cpu), b.links_valid,
                         a.ditches, b.ditches, sound[0].writes.size(), sound[1].writes.size(), original.hcount_seed, candidate.hcount_seed);
            return 1;
        }
        ++cases;
    }
    std::printf("%u wrestler hit resolutions matched through compatibility and direct calls with all candidate ROM reaction slots erased\n", cases);
    return 0;
}

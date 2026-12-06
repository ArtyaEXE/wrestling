#include "../machine_compare.h"
#include "../process_pool.h"
#include "../sound_writes.h"
#include "game/reactions.h"
#include "game/reaction_animations.h"
#include "game/damage_rules.h"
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

int check_reaction_animations(machine::Machine &original, machine::Machine &candidate)
{
    // Check the exact size of each original table, including the spare and referee rows
    // where present. Shared C++ rows must match every original copy.
    struct SingleTable { const char *name; ReactionAnimation reaction; unsigned slots; };
    constexpr SingleTable single[] = {
        {"__blk229#knockdwn", ReactionAnimation::knockdown, 10},
        {"knockdwn", ReactionAnimation::knockdown, 10},
        {"__blk259#losebal", ReactionAnimation::lose_balance, 10},
        {"__blk186#losebal", ReactionAnimation::lose_balance, 10},
        {"__blk329#losebal", ReactionAnimation::lose_balance, 9},
        {"__blk230#knee_hit", ReactionAnimation::quick_knee, 10},
        {"__blk243#fall_back2", ReactionAnimation::clothesline_fall, 9},
        {"__blk186#bncoff_dizzy", ReactionAnimation::dizzy_bounce, 10},
        {"__blk244#head_hit2", ReactionAnimation::earslap_head, 10},
        {"__blk255#get_buzz", ReactionAnimation::buzz, 10},
        {"hitblock_tbl", ReactionAnimation::block, 9},
        {"hitblock_flail_tbl", ReactionAnimation::block_flail, 9},
        {"fall_back_tbukl_tbl", ReactionAnimation::turnbuckle_fall, 9},
        {"head_hit2_sand_tbl", ReactionAnimation::sanded_head, 9},
        {"body_hit2_tbl", ReactionAnimation::projectile_body, 9},
        {"__blk270#fall_back", ReactionAnimation::fall_back, 10},
        {"__blk203#fall_back", ReactionAnimation::speed_kick_fall, 10},
        {"burn_tbl", ReactionAnimation::burn, 9},
    };
    struct FacingTable { const char *name; FacingReactionAnimation reaction; unsigned wrestlers; };
    constexpr FacingTable facing[] = {
        {"head_hit_tbl", FacingReactionAnimation::head_hit, 9},
        {"head_hit2_tbl", FacingReactionAnimation::head_hit2, 9},
        {"__blk224#head_hit2", FacingReactionAnimation::head_hit3, 10},
        {"__blk231#head_hit2", FacingReactionAnimation::head_hit3, 10},
        {"__blk268#head_hit2", FacingReactionAnimation::jump_kick_head, 10},
        {"knee_hit_tbl", FacingReactionAnimation::knee_hit, 10},
        {"body_hit_tbl", FacingReactionAnimation::body_hit, 9},
        {"bncoff", FacingReactionAnimation::run_bounce, 10},
        {"bncoff_gate", FacingReactionAnimation::gate_bounce, 10},
        {"__blk188#head_hit", FacingReactionAnimation::speed_kick_head, 10},
    };
    unsigned compared = 0;
    auto compare = [&](const char *name, unsigned slots, auto script) {
        const auto address = original.symbol(name);
        const auto offset = (address - machine::kRomBase) / 8;
        if (!address || offset + 4 * slots > candidate.rom.size()) return 2;
        for (unsigned slot = 0; slot < slots; ++slot) {
            const auto expected = gsp_rd(&original.cpu, address + 32 * slot, 32);
            const auto actual = script(slot);
            if (actual != expected) {
                std::fprintf(stderr, "reaction animation %s slot %u expected %08x, got %08x\n",
                             name, slot, expected, actual);
                return 1;
            }
            ++compared;
        }
        std::fill_n(candidate.rom.begin() + offset, 4 * slots, 0);
        return 0;
    };
    for (const auto &[name, reaction, slots] : single) {
        if (const int result = compare(name, slots, [&](unsigned slot) { return reaction_animation(reaction, slot); }))
            return result;
    }
    for (const auto &[name, reaction, wrestlers] : facing) {
        if (const int result = compare(name, 2 * wrestlers, [&](unsigned slot) {
                return facing_reaction_animation(reaction, slot / 2, slot % 2 == 0);
            })) return result;
    }
    if (const int result = compare("__blk235#splat_tbl", 3, projectile_splat_animation)) return result;
    if (projectile_splat_slot(3) != 0 || projectile_splat_slot(UINT32_MAX) != 0) return 1;
    std::printf("%u animation slots in %zu reaction and projectile tables match the original\n",
                compared, std::size(single) + std::size(facing) + 1);
    return 0;
}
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
    if (!sound_bench::erase_move_sound_tables(candidate)) return 2;
    auto sym = [&](const char *name){ return original.symbol(name); };
    gsp_native_clear();
    const auto table = sym("__blk256#hit_table");
    if (!table || !register_reactions(sym, error)) return 2;
    if (const int result = check_reaction_animations(original, candidate)) return result;
    const auto probe_fighter = sym("SPRCSTR");
    if (!probe_fighter) return 2;
    game_ram_bytes = original.ram.data();
    constexpr auto last_wrestler = eq::sound_h::W_LUGER;
    const auto original_number = gsp_rd(&original.cpu, probe_fighter + P::WRESTLERNUM, 16);
    struct ImpactTable { const char *name; ImpactAnimation impact; unsigned rows; };
    constexpr ImpactTable impact_tables[] = {
        {"fall_back_tbl", ImpactAnimation::fall_back, last_wrestler + 1},
        {"hitonground_tbl", ImpactAnimation::hit_on_ground, last_wrestler + 2},
    };
    unsigned impact_slots = 0;
    for (const auto &[name, impact, rows] : impact_tables) {
        const auto address = sym(name);
        const auto offset = (address - machine::kRomBase) / 8;
        if (!address || offset + 4 * rows > candidate.rom.size()) return 2;
        for (unsigned wrestler = 0; wrestler < rows; ++wrestler) {
            gsp_wr(&original.cpu, probe_fighter + P::WRESTLERNUM, 16, wrestler);
            const auto expected = gsp_rd(&original.cpu, address + 32 * wrestler, 32);
            if (fighter_impact_animation(&original.cpu, probe_fighter, impact) != expected) {
                std::fprintf(stderr, "%s has a different animation for wrestler %u\n", name, wrestler);
                return 1;
            }
            ++impact_slots;
        }
        std::fill_n(candidate.rom.begin() + offset, 4 * rows, 0);
    }
    gsp_wr(&original.cpu, probe_fighter + P::WRESTLERNUM, 16, original_number);
    std::printf("%u impact animation slots match the original reaction tables\n", impact_slots);
    for (uint32_t mode = 0; mode <= P::AMODE_NAPALM; ++mode) {
        const auto address = rd_long(&original.cpu, table + 32 * mode);
        if (strike_reaction_address(mode) == address && gsp_native_find(address)) continue;
        std::fprintf(stderr, "attack mode %u has reaction %08x, original slot is %08x\n",
                     mode, strike_reaction_address(mode), address);
        return 1;
    }
    const auto values = sym("damage_values"), offense = sym("offense_mods"), defense = sym("defense_mods");
    constexpr auto modes = P::AMODE_NAPALM + 1, fighters = 9u;
    if (!values || !offense || !defense || defense - offense != 16 * fighters) return 2;
    for (uint32_t mode = 0; mode < modes; ++mode) {
        for (const bool recent : {false, true}) {
            const auto expected = gsp_rd(&original.cpu, values + 32 * mode + 16 * recent, 16);
            const auto actual = combat::strike_damage(mode, recent);
            if (actual == expected) continue;
            std::fprintf(stderr, "attack mode %u %s damage %u, original %u\n", mode, recent ? "repeated" : "initial",
                         actual, expected);
            return 1;
        }
    }
    for (uint32_t fighter = 0; fighter < fighters; ++fighter) {
        if (combat::kOffenseFactor != 256 + gsp_rd(&original.cpu, offense + 16 * fighter, 16) ||
            combat::kDefenseFactor != 256 + gsp_rd(&original.cpu, defense + 16 * fighter, 16)) {
            std::fprintf(stderr, "fighter %u has different damage factors\n", fighter);
            return 1;
        }
    }
    for (const auto &[addr, bytes] : {std::pair{values, 4 * modes}, {offense, 2 * fighters}, {defense, 2 * fighters}}) {
        const auto offset = (addr - machine::kRomBase) / 8;
        if (offset + bytes > candidate.rom.size()) return 2;
        std::fill_n(candidate.rom.begin() + offset, bytes, 0);
    }
    // The dispatch runs on a copy of the CPU, but the invalid-state fault lands on the Machine's own record:
    // check that record, not the copy's stop.
    for (uint32_t invalid : {P::AMODE_NAPALM + 1, UINT32_MAX}) {
        auto cpu = candidate.cpu;
        candidate.cpu.stop = 0;
        StrikeEffects effects{7, 11};
        if (react_dispatch(&cpu, invalid, {}, effects) || !candidate.cpu.stop || cpu.sync_calls != candidate.cpu.sync_calls ||
            effects.damage != 7 || effects.movement != 11) {
            std::fprintf(stderr, "attack mode %u dispatched to the original (machine stop %d, calls %d/%d, damage %u, "
                         "movement %u)\n", invalid, candidate.cpu.stop, int(cpu.sync_calls),
                         int(candidate.cpu.sync_calls), effects.damage, effects.movement);
            return 1;
        }
        candidate.cpu.stop = 0;
    }
    // Test the linked C++ resolver with every corresponding ROM slot erased on the candidate only.
    const auto rom_offset = (table - machine::kRomBase) / 8;
    constexpr auto table_bytes = 4 * (P::AMODE_NAPALM + 1);
    if (rom_offset + table_bytes > candidate.rom.size()) return 2;
    std::fill_n(candidate.rom.begin() + rom_offset, table_bytes, 0);
    const auto recovery_table = sym("__blk185#hit_table");
    const auto recovery_offset = (recovery_table - machine::kRomBase) / 8;
    constexpr auto recovery_bytes = (P::AMODE_GUTPUSH + 1) * 8;
    if (!recovery_table || recovery_offset + recovery_bytes > candidate.rom.size()) return 2;
    std::fill_n(candidate.rom.begin() + recovery_offset, recovery_bytes, 0);
    std::printf("%u reaction addresses and %u damage words match the original tables\n", modes, 2 * (modes + fighters));
    cleanup = sym("hit_stuff"); turnbuckle = sym("hit_ontbukl"); punch = sym("hit_punch");
    ditch = sym("ditch_getup_meter"); collis_off = sym("wres_collis_off");
    damage = sym("hit_damage_pending");
    getup = sym("set_getup_time");
    const auto initial = original.ram;
    enum Trial { normal, run_hit, run_miss, guard, stomp, elbow, corner, puppet, puppet2, head_grab, hitcheck,
                 recent_50, recent_51, special, expired, large_special, ordinary_risk, taunt, already_hit,
                 no_life_run, separate_after_contact, flykick, fifth, sixth, sixth_combo, airborne,
                 ignored_elbow, ignored_stomp, last_point_push, last_point_gutpush,
                 fire_punch_alias, stomp_alias, second_stomp_alias, grab_hold_alias, grab_fling_alias,
                 run_dizzy, run_meter, run_blocked, run_airborne, gutpush_blocked, holding_a_peer, dropping_a_peer,
                 stale_hold, holding_the_attacker, wakes_knockout, withdraw_victim_meter, ground_elbow, ground_stomp,
                 uppercut, uppercut_teammate, uppercut_dead_mate, uppercut_blocked, uppercut_equal_x,
                 combo_uprcut_first, combo_uprcut_repeat, combo_uprcut_blocked, kick_body, kick_blocked, super_kick_blocked,
                 flykick_below_limit, flykick_at_limit, flykick_blocked, lex_flykick, spin_low, spin_high, jump_high,
                 clothesline, boot_airborne, boot_standing, bigknee, bigstomp_high, bigstomp_combo, bigstomp_at_20,
                 bigstomp_below_20, bigelbow_low,
                 bigelbow_high, shawn_kick, shawn_knockdown, hammer, flyelbow, guarded_flyelbow,
                 forced_hold, forced_hold_blocked, grounded_hold, unready_hold, timed_head_grab, protected_head_grab,
                 toss_safe, toss_down_away, toss_down_toward, toss_away_only, toss_down_only,
                 buzzer, buzzer_blocked, buzzer_last_point, headbutt, headbutt_lift, headbutt_stay, boxing_punch,
                 backhand_low, backhand_high, ear_slap, knee, head_knees, urn_high, tomb_ground, slash_down, slash_up,
                 slash_dead, haymaker,
                 high_attack_cases };
    // The recovery table ends at 47. The optional long for attack 53, 54 or 55
    // would be non-code. Exercise the actual hit dispatch and observe the GETUP entry.
    const uint32_t high_attacks[] = {P::AMODE_PUPPET_NOFLAIL, P::AMODE_PUPPET_TOSS, P::AMODE_NAPALM};
    const uint32_t victim_modes[] = {P::MODE_NORMAL, P::MODE_BLOCK, P::MODE_ONTURNBKL, P::MODE_ONGROUND, P::MODE_DEAD};
    constexpr int mode_count = sizeof(victim_modes) / sizeof(victim_modes[0]);
    constexpr int count = high_attack_cases + mode_count * (sizeof(high_attacks) / sizeof(high_attacks[0]));
    unsigned cases = 0;
    for (bool direct : {false, true})
    for (unsigned side : {0u, 1u}) for (unsigned id : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u}) for (int t = 0; t < count; ++t) {
        const bool legacy_elbow = t == flyelbow || t == guarded_flyelbow;
        if (direct && legacy_elbow) continue;
        Observation observations[2];
        sound_bench::Output sound[2];
        for (auto *m : {&original, &candidate}) {
            const unsigned port = m == &candidate;
            auto &c = m->cpu;
            c.running_slice = GSP_SYNC_CALL;
            m->ram = initial;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            gsp_set_st(&c, 0x30);
            for (auto &r : c.r) r = 0;
            process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
            const auto attacker = sym("SPRCSTR") + side * eq::mproc::SPRCSIZ;
            const auto victim = sym("SPRCSTR") + (1 - side) * eq::mproc::SPRCSIZ;
            const auto peer = sym("SPRCSTR") + 2 * eq::mproc::SPRCSIZ;
            const auto meter = sym("PRCSTR");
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
            const auto add_meter = [&](uint32_t owner) {
                namespace M = eq::mproc;
                wr_long(&c, sym("FREE"), rd_long(&c, meter));
                wr_long(&c, sym("ACTIVE"), meter);
                wr_long(&c, meter, 0);
                wr_long(&c, meter + M::PA8, 0x1234);
                wr_long(&c, meter + M::PA9, 0x4321);
                wr_long(&c, meter + M::PA10, owner);
                wr_long(&c, meter + M::PA11, 0x5678);
                c.r[A11] = 0x8765;
                wr_long(&c, owner + P::METER_PROC, meter);
                wr_word(&c, owner + P::GETUP_TIME, 60);
            };
            if (t >= run_dizzy && t <= gutpush_blocked) {
                wr_word(&c, attacker + P::OBJ_XPOSINT, side ? 45 : 15);
                wr_word(&c, victim + P::OBJ_XPOSINT, side ? 15 : 45);
                wr_word(&c, attacker + P::FACING_DIR, side ? eq::game::MOVE_UP : eq::game::MOVE_DOWN);
            }
            if (t >= uppercut && t < high_attack_cases) {
                wr_word(&c, attacker + P::OBJ_XPOSINT, side ? 45 : 15);
                wr_word(&c, victim + P::OBJ_XPOSINT, side ? 15 : 45);
                wr_word(&c, victim + P::FACING_DIR, side ? eq::game::MOVE_UP : eq::game::MOVE_DOWN);
                wr_word(&c, victim + P::GROUND_Y, 3);
            }
            if (t == uppercut_equal_x) {
                // The attacker and the victim share the X: the away decision takes its "not right" branch.
                wr_word(&c, attacker + P::OBJ_XPOSINT, 30);
                wr_word(&c, victim + P::OBJ_XPOSINT, 30);
            }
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
            case run_dizzy:
                attack = P::AMODE_RUN;
                wr_word(&c, attacker + P::PLYR_DIZZY, 30);
                break;
            case run_meter: attack = P::AMODE_RUN; add_meter(attacker); break;
            case run_blocked: attack = P::AMODE_RUN; mode = P::MODE_BLOCK; break;
            case run_airborne: attack = P::AMODE_RUN; mode = side ? P::MODE_INAIR : P::MODE_INAIR2; break;
            case gutpush_blocked: attack = P::AMODE_GUTPUSH; mode = P::MODE_BLOCK; break;
            case holding_a_peer: case dropping_a_peer: case stale_hold: case holding_the_attacker: {
                attack = P::AMODE_GRABHOLD;
                const auto held = t == holding_the_attacker ? attacker : peer;
                wr_long(&c, victim + P::ATTACH_PROC, held);
                wr_long(&c, held + P::ATTACH_PROC, t == stale_hold ? attacker : victim);
                if (held == peer) {
                    wr_word(&c, peer + P::WRESTLERNUM, 2);
                    wr_word(&c, peer + P::PLYRMODE, t == dropping_a_peer ? P::MODE_INAIR : P::MODE_HEADHELD);
                }
                break;
            }
            case wakes_knockout:
                attack = P::AMODE_GRABHOLD;
                wr_word(&c, victim + P::STATUS_FLAGS, P::M_KOD | P::M_SMART_ATTACK);
                wr_long(&c, victim + P::SMART_TARGET, attacker);
                wr_word(&c, victim + eq::mproc::PTIME, 80);
                break;
            case withdraw_victim_meter:
                attack = P::AMODE_GRABHOLD;
                mode = P::MODE_RUNNING;
                add_meter(victim);
                break;
            case ground_elbow: attack = P::AMODE_LBOWDROP; mode = P::MODE_ONGROUND; break;
            case ground_stomp: attack = P::AMODE_BUTTSTOMP; mode = P::MODE_ONGROUND; break;
            case uppercut_teammate: case uppercut_dead_mate:
                wr_long(&c, sym("process_ptrs") + 64, peer);
                wr_word(&c, peer + P::PLYR_SIDE, 1 - side);
                wr_word(&c, peer + P::PLYRMODE, t == uppercut_teammate ? P::MODE_NORMAL : P::MODE_DEAD);
                [[fallthrough]];
            case uppercut: case uppercut_blocked: case uppercut_equal_x:
                attack = P::AMODE_UPRCUT;
                if (t == uppercut_blocked) mode = P::MODE_BLOCK;
                break;
            case combo_uprcut_first: case combo_uprcut_repeat: case combo_uprcut_blocked:
                attack = P::AMODE_UPRCUT2;
                wr_word(&c, attacker + P::RPT_COUNT, t == combo_uprcut_first ? 1 : 2);
                if (t == combo_uprcut_blocked) mode = P::MODE_BLOCK;
                break;
            case kick_body: case kick_blocked: case super_kick_blocked:
                attack = t == super_kick_blocked ? P::AMODE_SUPER_KICK : P::AMODE_KICK;
                if (t != kick_body) mode = P::MODE_BLOCK;
                wr_word(&c, victim + P::USR_VAR1, 19);
                break;
            case flykick_below_limit: case flykick_at_limit: case flykick_blocked: case lex_flykick:
            case flyelbow: case guarded_flyelbow: {
                attack = P::AMODE_FLYKICK;
                const unsigned magnitude = t == flykick_below_limit ? 0x3fffe : 0x40000;
                wr_long(&c, attacker + P::OBJ_XVEL, side ? 0u - magnitude : magnitude);
                if (t == flykick_blocked || t == guarded_flyelbow) mode = P::MODE_BLOCK;
                if (t == lex_flykick) wr_long(&c, attacker + P::ANIBASE, sym("lex_super_kick_anim"));
                break;
            }
            case spin_low: case spin_high: case jump_high:
                attack = t == jump_high ? P::AMODE_JUMPKICK : P::AMODE_SPINKICK;
                wr_word(&c, victim + P::OBJ_YPOSINT, t == spin_low ? 22 : 23);
                break;
            case clothesline:
                attack = P::AMODE_CLINE;
                wr_long(&c, attacker + P::OBJ_ZPOS, 0x0008f080);
                wr_long(&c, attacker + P::OBJ_ZVEL, 0x40000);
                wr_long(&c, attacker + P::OBJ_XVEL, side ? 0 : 0x30000);
                break;
            case boot_airborne: case boot_standing:
                attack = P::AMODE_BIGBOOT;
                mode = t == boot_airborne ? P::MODE_INAIR : P::MODE_NORMAL;
                break;
            case bigknee: attack = P::AMODE_BIGKNEE; break;
            case bigstomp_high: case bigstomp_combo:
                attack = t == bigstomp_combo ? P::AMODE_BSTOMP2 : P::AMODE_BSTOMP;
                mode = P::MODE_INAIR;
                wr_word(&c, attacker + P::COMBO_COUNT, t == bigstomp_combo ? 2 : 0);
                wr_word(&c, victim + P::OBJ_YPOSINT, 25);
                break;
            case bigstomp_at_20: case bigstomp_below_20:
                // The bounce threshold: exactly 20 above the floor is high, 19 is not.
                attack = P::AMODE_BSTOMP;
                mode = P::MODE_INAIR;
                wr_word(&c, victim + P::OBJ_YPOSINT, t == bigstomp_at_20 ? 20 : 19);
                break;
            case bigelbow_low: case bigelbow_high:
                attack = P::AMODE_BLBOWDROP;
                wr_word(&c, victim + P::OBJ_YPOSINT, t == bigelbow_low ? 22 : 23);
                break;
            case shawn_kick: case shawn_knockdown:
                attack = t == shawn_knockdown ? P::AMODE_SHNSPDKIK2 : P::AMODE_SHNSPDKIK;
                wr_word(&c, victim + P::USR_VAR1, 19);
                wr_long(&c, attacker + P::OBJ_ZVEL, 0x40000);
                break;
            case hammer: attack = P::AMODE_HAMMER; break;
            case forced_hold: case forced_hold_blocked:
                attack = P::AMODE_PUPPET;
                if (t == forced_hold_blocked) mode = P::MODE_BLOCK;
                break;
            case grounded_hold: case unready_hold:
                attack = P::AMODE_PUPPET2;
                mode = P::MODE_ONGROUND;
                wr_word(&c, victim + P::GETUP_TIME, t == grounded_hold ? 40 : 0);
                break;
            case timed_head_grab: case protected_head_grab:
                attack = P::AMODE_PUPPET_HDGRAB;
                mode = P::MODE_BLOCK;
                wr_word(&c, victim + P::SAFE_TIME, t == protected_head_grab ? 10 : 0);
                break;
            case toss_safe: case toss_down_away: case toss_down_toward: case toss_away_only: case toss_down_only: {
                namespace G = eq::game;
                attack = P::AMODE_PUPPET_TOSS;
                mode = P::MODE_BLOCK;
                const auto toward = side ? G::MOVE_RIGHT : G::MOVE_LEFT, away = toward ^ (G::MOVE_LEFT | G::MOVE_RIGHT);
                const auto direction = t == toss_down_toward ? toward : t == toss_down_only ? 0u : away;
                wr_word(&c, victim + P::NEW_FACING_DIR, toward);
                wr_word(&c, victim + P::STICK_VAL_CUR, direction | (t == toss_away_only ? 0u : G::MOVE_DOWN));
                wr_word(&c, victim + P::SAFE_TIME, t == toss_safe ? 10 : 0);
                break;
            }
            case buzzer: case buzzer_blocked: case buzzer_last_point:
                attack = P::AMODE_BUZZ;
                if (t == buzzer_blocked) mode = P::MODE_BLOCK;
                if (t == buzzer_last_point)
                    wr_word(&c, sym("life_data") + L::PLT_SIZE * (1 - side) + L::PLT_LIFE, 1);
                break;
            case headbutt: attack = P::AMODE_HDBUTT; break;
            case headbutt_lift: attack = P::AMODE_HDBUTT2; break;
            case headbutt_stay:
                attack = P::AMODE_HDBUTT_STAY;
                wr_long(&c, victim + P::OBJ_XVEL, 0x30000);
                break;
            case boxing_punch: attack = P::AMODE_BOXPUNCH; break;
            case backhand_low: case backhand_high:
                attack = P::AMODE_BACKHAND;
                wr_word(&c, victim + P::OBJ_YPOSINT, t == backhand_low ? 22 : 23);
                break;
            case ear_slap: attack = P::AMODE_EARSLAP; break;
            case knee:
                attack = P::AMODE_KNEE;
                wr_long(&c, attacker + P::OBJ_XVEL, side ? 0x80000u : 0xfff80000u);
                break;
            case head_knees: attack = P::AMODE_HEADKNEES; break;
            case urn_high:
                attack = P::AMODE_HDBUTT3;
                wr_word(&c, victim + P::OBJ_YPOSINT, 23);
                break;
            case tomb_ground: attack = P::AMODE_TOMB; mode = P::MODE_ONGROUND; break;
            case slash_down: case slash_up: case slash_dead:
                attack = t == slash_up ? P::AMODE_HEADUSLASH : P::AMODE_HEADDSLASH;
                if (t == slash_dead)
                    wr_word(&c, sym("life_data") + L::PLT_SIZE * (1 - side) + L::PLT_LIFE, 0);
                break;
            case haymaker: attack = P::AMODE_HAYMAKER; break;
            case last_point_push: case last_point_gutpush:
                attack = t == last_point_push ? P::AMODE_PUSH : P::AMODE_GUTPUSH;
                wr_word(&c, sym("life_data") + L::PLT_SIZE * (1-side) + L::PLT_LIFE, 1);
                wr_long(&c, attacker + P::OBJ_XVEL, 0x40000);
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
            const bool try_hold = t >= forced_hold && t <= toss_down_only;
            wr_word(&c, attacker + P::ANIMODE, eq::anim::MODE_CHECKHIT | (try_hold ? eq::anim::MODE_STATUS : 0));
            wr_word(&c, attacker + P::HITBLOCKER, try_hold);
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
            const auto entry = sym(legacy_elbow ? "hit_flyelbow" : "wrestler_hit");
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
            const auto lift = rd_long(&c, victim + P::OBJ_YVEL);
            bool motion = true;
            if (t >= uppercut && t <= uppercut_dead_mate) {
                const auto height = id == eq::sound_h::W_TAKER ? (t == uppercut_teammate ? 11u : 18u) :
                    id == eq::sound_h::W_YOKO ? 15u : 13u;
                motion = lift == (height << 16);
            } else if (t == combo_uprcut_first || t == combo_uprcut_repeat) {
                motion = lift == (t == combo_uprcut_first ? 0x70000u : 0x30000u);
            } else if ((t >= flykick_below_limit && t <= lex_flykick) || legacy_elbow) {
                const uint32_t rebound = t == flykick_below_limit ? 0x1ffff : 0x40000;
                const bool blocks_rebound = t == flykick_blocked || t == guarded_flyelbow;
                const bool rebound_right = bool(side) != (t == flyelbow);
                motion = rd_long(&c, attacker + P::OBJ_XVEL) == (rebound_right ? rebound : 0u - rebound);
                motion &= rd_word(&c, victim + P::GETUP_TIME) == (blocks_rebound ? 0 : eq::game::STAY_TIME);
            } else if (t == clothesline) {
                motion = rd_long(&c, attacker + P::OBJ_ZVEL) == 0 &&
                    rd_long(&c, victim + P::OBJ_ZPOS) == 0x0007f080 &&
                    rd_long(&c, victim + P::OBJ_XVEL) == (side ? 0xfffd0000u : 0x30000u);
            }
            if (!motion) {
                std::fprintf(stderr, "motion changed in trial %d candidate %u side %u wrestler %u\n", t, port, side, id);
                return port ? 1 : 2;
            }
            if (legacy_elbow) continue;
            if (try_hold || t == buzzer || t == buzzer_blocked) {
                const bool linked = t == forced_hold || t == grounded_hold || t == timed_head_grab ||
                    t == toss_down_toward || t == toss_away_only || t == toss_down_only || t == buzzer;
                const auto stamp = rd_word(&c, victim + P::HEAD_GRAB_TIME);
                if (rd_long(&c, attacker + P::ATTACH_PROC) != (linked ? victim : 0) ||
                    rd_long(&c, victim + P::ATTACH_PROC) != (linked ? attacker : 0) ||
                    (t == unready_hold && (rd_word(&c, attacker + P::ANIMODE) & eq::anim::MODE_STATUS)) ||
                    (t == grounded_hold && rd_word(&c, victim + P::GETUP_TIME)) ||
                    (t == timed_head_grab && (stamp != (clock & 0xffff) || rd_word(&c, attacker + P::HITBLOCKER)))) {
                    std::fprintf(stderr, "hold outcomes changed in trial %d candidate %u side %u wrestler %u\n", t, port, side, id);
                    return port ? 1 : 2;
                }
            }
            if (t == headbutt_stay &&
                (rd_word(&c, victim + P::DELAY_METER) != 6 * 60 || rd_long(&c, victim + P::OBJ_XVEL))) {
                std::fprintf(stderr, "standing headbutt changed in trial %d candidate %u\n", t, port);
                return port ? 1 : 2;
            }
            const bool yoko_rejects_with_meter = t == run_meter && id == eq::sound_h::W_YOKO;
            if (((t == run_meter && !yoko_rejects_with_meter) || t == withdraw_victim_meter) &&
                (rd_long(&c, meter + eq::mproc::PWAKE) != sym("slide_offscr") ||
                 rd_word(&c, meter + eq::mproc::PROCID) != eq::game::GETUP_PID ||
                 rd_long(&c, meter + eq::mproc::PA8) != 0x1234 || rd_long(&c, meter + eq::mproc::PA9) != 0x4321 ||
                 rd_long(&c, meter + eq::mproc::PA10) != (t == run_meter ? attacker : victim) ||
                 rd_long(&c, meter + eq::mproc::PA11) != (t == run_meter ? victim : 0x8765))) {
                std::fprintf(stderr, "trial %d candidate %u did not restart the active meter: wake %08x, "
                             "locals %08x/%08x/%08x/%08x\n", t, port, rd_long(&c, meter + eq::mproc::PWAKE),
                             rd_long(&c, meter + eq::mproc::PA8), rd_long(&c, meter + eq::mproc::PA9),
                             rd_long(&c, meter + eq::mproc::PA10), rd_long(&c, meter + eq::mproc::PA11));
                return port ? 1 : 2;
            }
            if (t == holding_a_peer || t == dropping_a_peer || t == stale_hold || t == holding_the_attacker) {
                const auto held = t == holding_the_attacker ? attacker : peer;
                const auto expected_link = t == stale_hold ? attacker : t == holding_the_attacker ? victim : 0;
                if (rd_long(&c, victim + P::ATTACH_PROC) || rd_long(&c, held + P::ATTACH_PROC) != expected_link ||
                    ((t == holding_a_peer || t == dropping_a_peer) && !rd_long(&c, held + P::ANIBASE))) {
                    std::fprintf(stderr, "trial %d candidate %u left the wrong hold or animation\n", t, port);
                    return port ? 1 : 2;
                }
            }
            if (t == wakes_knockout &&
                (rd_word(&c, victim + P::STATUS_FLAGS) != P::M_NO_KO || rd_long(&c, victim + P::SMART_TARGET) ||
                 rd_word(&c, victim + eq::mproc::PTIME) != 1)) {
                std::fprintf(stderr, "trial %d candidate %u kept knockout or smart targeting\n", t, port);
                return port ? 1 : 2;
            }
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
                const bool rejected = t == run_miss || yoko_rejects_with_meter;
                if (t == flykick && !obs->recoveries) {
                    std::fprintf(stderr, "flykick positive control missed GETUP (side %u, id %u)\n", side, id);
                    return 1;
                }
                if (t >= high_attack_cases && obs->recoveries) {
                    std::fprintf(stderr, "attack %u, victim mode %u entered GETUP\n", attack, mode);
                    return 1;
                }
                if (!obs->links_valid || obs->cleanups != unsigned(!rejected) || obs->turnbuckles != unsigned(t == corner || (t >= high_attack_cases && mode == P::MODE_ONTURNBKL)) ||
                    obs->ditches != unsigned(t == separate_after_contact || t == withdraw_victim_meter) ||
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
    std::printf("%u wrestler hit resolutions matched through compatibility and direct calls with candidate ROM "
                "reaction, animation, recovery and damage tables erased\n", cases);
    return 0;
}

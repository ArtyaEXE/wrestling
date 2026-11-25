// LIFEBAR.ASM (Jason Skiles): life bars and the players' health.
//
// Block addresses below are the original's (gen/c/gsp_LIFEBAR.c, "case 0x...: GSP_ENTER(c, addr, n)"), written as
// they appear there so the native code can be read side by side with it; register_lifebar checks that the symbol
// table puts the routines where these addresses assume.
#include "native/native.h"

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

// Player life table (LIFEBAR.ASM): NUM_WRES entries of PLT_SIZE bits.
constexpr uint32_t PLT_LIFE = 0x00;      // UHW life pixels
constexpr uint32_t PLT_SIZE_SHIFT = 6;   // PLT_SIZE = 40h bits
constexpr uint32_t LIFE_MAX = 0xA3;      // full life bar (163)
constexpr uint32_t DANGER_LIFE = 30;     // the bar starts flashing at or below this
constexpr uint32_t PROC_PTR_SHIFT = 5;   // process_ptrs: one long per player

// Wrestler process fields (PLYR.EQU), bit offsets.
constexpr uint32_t WHOHITME = 0x4E0;     // long: the process that hit us last
constexpr uint32_t PLYR_TYPE = 0x5A0;    // PTYPE_*
constexpr uint32_t PLYR_SIDE = 0x5B0;    // team
constexpr uint32_t PLYRMODE = 0x5C0;     // MODE_*
constexpr uint32_t COMBO_COUNT = 0xAF0;  // hits in the attacker's current combo
constexpr uint32_t LAST_DAMAGE = 0xD50;  // PCNT when last damaged
constexpr uint32_t DAMAGE_GIVEN = 0xDC0; // damage this wrestler has done (statistics)
constexpr uint32_t MODE_DEAD = 9;
constexpr uint32_t PTYPE_DRONE = 1;
constexpr uint32_t DRONE_SLOTS = 5;      // NUM_WRES - 2: process_ptrs entries after the two players

// adjust_health's layout at historicalsource 1280555.
constexpr uint32_t ADJUST_HEALTH = 0xFF990040u;
constexpr uint32_t DMG_OK = 0xFF990B10u;           // __blk314#dmg_ok
constexpr uint32_t AFTER_TEAMMATES = 0xFF990C20u;  // return address of calla ck_any_teammates
constexpr uint32_t CREATE_FLASH = 0xFF990C30u;     // CREATE FLASH_PID,flash_obj (still the original's)
constexpr uint32_t NO_DANGER = 0xFF990CD0u;        // __blk314#no_danger_proc
constexpr uint32_t DEATH = 0xFF990D00u;            // the wrestler is dead: still the original's
constexpr uint32_t NOT_DEAD = 0xFF991DA0u;         // __blk314#not_dead
constexpr uint32_t ALREADY_DEAD = 0xFF991D30u;     // __blk314#already_dead (still the original's)
constexpr uint32_t DAMAGE_MOD_TABLE = 0xFF991DE0u; // __blk314#damage_mod_table

// Addresses from the symbol table.
uint32_t life_data, process_ptrs, royal_rumble, dam_mult, buddy_mode_on, pstatus, speed_adjustment, pcnt;
uint32_t actual_plyrnum, ck_any_teammates, instant_combos_on;

// Branches (native.h Probe): which of them the test sessions reach.
Probe p_shared_bar("adjust_health/royal rumble: shared bar");
Probe p_already_dead("adjust_health/hit while already dead");
Probe p_heal("adjust_health/life given back");
Probe p_no_attacker("adjust_health/damage, a10 not the hitter");
Probe p_team_half("adjust_health/teammate hit, 8-on-1: half");
Probe p_team_1px("adjust_health/teammate hit: 1 pixel");
Probe p_combo("adjust_health/combo hit");
Probe p_combo_cap("adjust_health/combo hit, capped at 4");
Probe p_multiplier("adjust_health/damage multiplier");
Probe p_plain("adjust_health/plain hit");
Probe p_mod_8on1("adjust_health/scale: 8-on-1");
Probe p_mod_buddy("adjust_health/scale: buddy mode");
Probe p_mod_rumble("adjust_health/scale: royal rumble");
Probe p_mod_attract("adjust_health/scale: attract (no drones)");
Probe p_mod_drones("adjust_health/scale: drones counted");
Probe p_target_player("adjust_health/scale: target is a player");
Probe p_target_drone("adjust_health/scale: target is a drone");
Probe p_stats("adjust_health/attacker damage statistics");
Probe p_alive("adjust_health/alive after");
Probe p_clamp_max("adjust_health/clamped to LIFE_MAX");
Probe p_spared("adjust_health/killing blow spared (5 left)");
Probe p_dead("adjust_health/killing blow");
Probe p_attract_alive("adjust_health/killing blow in attract: refilled");
Probe p_danger("adjust_health/life fell to 30 or less: teammates checked (original call)");
Probe p_flash("adjust_health/danger flash process created (original)");
Probe p_survived("adjust_health/survived: returned natively");
Probe p_death("adjust_health/death handling (original)");
Probe p_stopped("adjust_health/stopped at a block, original went on");

// get_health: a0 = remaining life of player a1 (PLYRNUM); Z set when none is left. a1 is preserved.
//
//   PUSH a1 / X64 a1 / addi life_data,a1 / move *a1(PLT_LIFE),a0 / PULL a1 / TEST a0 / rets
int get_health(gsp_t *c)
{
    charge(c, 7);
    // PUSH a1 (a field-1 store below SP; kept so the stack memory matches the original's)
    c->r[GSP_SP] -= c->fs[1];
    gsp_st(c, c->r[GSP_SP], 1, c->r[A1]);
    // entry address; the shift and add leave C and V as the original does
    const uint32_t entry = gsp_add(c, gsp_sll(c, c->r[A1], PLT_SIZE_SHIFT), life_data, 0);
    const uint32_t life = gsp_ld(c, entry + PLT_LIFE, 0);
    // PULL a1
    c->r[A1] = gsp_ld(c, c->r[GSP_SP], 1);
    c->r[GSP_SP] += c->fs[1];
    // TEST a0: N and Z from the life, V cleared (C stays from the add)
    c->r[A0] = mov(c, life);
    c->pc = gsp_pop(c);
    return 1;
}

// ENTER that also counts where native code handed over (for the coverage report).
#define BLOCK(addr, n)                          \
    do {                                        \
        if (!enter(c, (addr), (n))) {           \
            hit(p_stopped);                     \
            return 1;                           \
        }                                       \
    } while (0)

// #no_danger_proc onwards: alive -> PULL and return with carry clear (native); dead -> the original's death handling.
int after_danger_check(gsp_t *c)
{
    BLOCK(NO_DANGER, 2);
    c->r[A3] = mov(c, c->r[A3]);                                    // TEST a3
    if (c->z) {
        hit(p_death);
        return continue_original(c, DEATH);
    }
    BLOCK(NOT_DEAD, 3);
    hit(p_survived);
    pop_regs(c, {A13, A10, A8, A5, A4, A3, A1});                    // PULL a1,a3,a4,a5,a8,a10,a13
    c->c = 0;                                                       // clrc: alive
    c->pc = gsp_pop(c);                                             // rets
    return 1;
}

// adjust_health: changes a wrestler's health. The calculation and the common outcome (still alive) are native; the
// danger flash process and the death handling (fall animation, sounds, modes) are still the original's.
//
// In:  a0 = health change (negative: damage), a1 = PLYRNUM of the wrestler hit, a10 = attacker's process.
// Out: carry set if the wrestler is dead after this (even if he already was), clear if alive.
int adjust_health(gsp_t *c)
{
    charge(c, 4);                                                   // 0xFF990040 (checked by GSP_NATIVE)
    push_regs(c, {A1, A3, A4, A5, A8, A10, A13});
    gsp_st(c, actual_plyrnum, 0, c->r[A1]);                         // the real PLYRNUM, for the death handling

    // Royal rumble: the two humans share player 0's life bar.
    c->r[A14] = mov_ld(c, royal_rumble, 0);
    if (!c->z) {
        BLOCK(0xFF9900D0u, 2);
        gsp_sub(c, c->r[A1], 1, 0);
        if (c->z) {
            BLOCK(0xFF990100u, 1);
            c->r[A1] = 0;
            c->z = 1;
            hit(p_shared_bar);
        }
    }

    // The wrestler's process and life table entry.
    BLOCK(0xFF990110u, 10);
    c->r[A13] = mov(c, c->r[A1]);
    c->r[A13] = gsp_add(c, gsp_sll(c, c->r[A13], PROC_PTR_SHIFT), process_ptrs, 0);
    c->r[A13] = mov_ld(c, c->r[A13], 1);
    c->r[A5] = mov(c, c->r[A1]);
    c->r[A5] = gsp_add(c, gsp_sll(c, c->r[A5], PLT_SIZE_SHIFT), life_data, 0);
    c->r[A4] = mov_ld(c, c->r[A5] + PLT_LIFE, 0);                    // current life
    mov(c, c->r[A0]);
    const uint32_t wrestler = c->r[A13], attacker = c->r[A10];

    // Damage to a wrestler who is already dead: nothing more to take.
    if (c->n) {
        BLOCK(0xFF990200u, 3);
        c->r[A14] = mov_ld(c, wrestler + PLYRMODE, 0);
        gsp_sub(c, c->r[A14], MODE_DEAD, 0);
        if (c->z) {
            hit(p_already_dead);
            return continue_original(c, ALREADY_DEAD);
        }
    }

    // Multipliers apply to damage only, and only when a10 really is the one who hit us.
    BLOCK(0xFF990260u, 2);
    mov(c, c->r[A0]);
    if (!c->n) hit(p_heal);
    if (c->n) {
        BLOCK(0xFF990280u, 2);
        c->r[A14] = mov_ld(c, wrestler + WHOHITME, 1);
        bool valid = !c->z;
        if (valid) {
            BLOCK(0xFF9902B0u, 2);
            gsp_sub(c, attacker, c->r[A14], 0);
            valid = c->z;
        }
        if (!valid) hit(p_no_attacker);
        if (valid) {
            // Teammates do 1 pixel of damage to each other; in the 8-on-1 final, half.
            BLOCK(0xFF9902D0u, 4);
            c->r[A3] = mov_ld(c, attacker + PLYR_SIDE, 0);
            c->r[A14] = mov_ld(c, wrestler + PLYR_SIDE, 0);
            c->r[A14] ^= c->r[A3];
            c->z = c->r[A14] == 0;
            if (c->z) {
                BLOCK(0xFF990330u, 1);
                const int final_8on1 = call_is_8_on_1(c, 0xFF990360u);
                if (final_8on1 < 0) return 1;
                BLOCK(0xFF990360u, 1);
                if (final_8on1) {
                    hit(p_team_half);
                    BLOCK(0xFF990370u, 2);
                    c->r[A0] = gsp_sra(c, c->r[A0], 1);
                } else {
                    hit(p_team_1px);
                    BLOCK(0xFF990390u, 1);
                    c->r[A0] = mov(c, 0xFFFFFFFFu);
                }
            }

            BLOCK(0xFF9903B0u, 2);
            c->r[A14] = mov_ld(c, attacker + COMBO_COUNT, 0);
            if (!c->z) {
                // A combo: the damage is the hit number less ten, at most 4 (hits 1-6 do 9-4), and the
                // pending multiplier is dropped.
                hit(p_combo);
                BLOCK(0xFF9903E0u, 6);
                c->r[A0] = mov(c, c->r[A14]);
                c->r[A14] = 0;
                c->z = 1;
                gsp_st(c, dam_mult, 0, 0);
                c->r[A0] = gsp_sub(c, c->r[A0], 10, 0);
                gsp_sub(c, c->r[A0], 0xFFFFFFFCu, 0);
                if (!((c->n ^ c->v) || c->z)) {
                    hit(p_combo_cap);
                    BLOCK(0xFF990470u, 2);
                    c->r[A0] = mov(c, 0xFFFFFFFCu);
                }
            } else {
                // No combo: a multiplier of n makes the damage (n+1)/2 times as large, once.
                BLOCK(0xFF9904A0u, 2);
                c->r[A9] = mov_ld(c, dam_mult, 0);
                if (c->z) hit(p_plain);
                if (!c->z) {
                    hit(p_multiplier);
                    BLOCK(0xFF9904E0u, 1);
                    c->r[A14] = mov(c, c->r[A0]);
                    do {
                        BLOCK(0xFF9904F0u, 2);
                        c->r[A0] = gsp_add(c, c->r[A0], c->r[A14], 0);
                    } while (--c->r[A9] != 0);
                    BLOCK(0xFF990510u, 3);
                    c->r[A0] = gsp_sra(c, c->r[A0], 1);
                    c->r[A14] = 0;
                    c->z = 1;
                    gsp_st(c, dam_mult, 0, 0);
                }
            }
        }
    }

    // Damage scales with the kind of match (drones in play, 8-on-1, buddy mode, royal rumble) and with whether the
    // target is a drone or a player: #damage_mod_table, 8.8 fixed point.
    BLOCK(0xFF990560u, 2);
    mov(c, c->r[A0]);
    if (c->n) {
        BLOCK(0xFF990580u, 3);
        push_regs(c, {A1, A2, A3});
        c->r[A3] = 4;                                               // 8-on-1
        const int final_8on1 = call_is_8_on_1(c, 0xFF9905E0u);
        if (final_8on1 < 0) return 1;
        BLOCK(0xFF9905E0u, 1);
        if (final_8on1) hit(p_mod_8on1);
        if (!final_8on1) {
            BLOCK(0xFF9905F0u, 3);
            c->r[A3] = 5;                                           // buddy mode
            c->r[A14] = mov_ld(c, buddy_mode_on, 0);
            if (!c->z) hit(p_mod_buddy);
            if (c->z) {
                BLOCK(0xFF990640u, 3);
                c->r[A3] = 6;                                       // royal rumble (8-on-2)
                c->r[A14] = mov_ld(c, royal_rumble, 0);
                if (!c->z) hit(p_mod_rumble);
                if (c->z) {
                    // otherwise the number of drones in play (none in attract mode)
                    BLOCK(0xFF990690u, 3);
                    c->r[A3] = 0;
                    c->z = 1;
                    c->r[A14] = mov_ld(c, pstatus, 0);
                    hit(c->z ? p_mod_attract : p_mod_drones);
                    if (!c->z) {
                        BLOCK(0xFF9906E0u, 2);
                        c->r[A1] = mov(c, process_ptrs + 0x40);
                        c->r[A2] = mov(c, DRONE_SLOTS);
                        for (;;) {
                            BLOCK(0xFF990730u, 2);
                            c->r[A14] = gsp_ld(c, c->r[A1], 1);
                            c->r[A1] += c->fs[1];
                            mov(c, c->r[A14]);
                            if (c->z) break;
                            BLOCK(0xFF990750u, 2);
                            c->r[A3] = gsp_add(c, c->r[A3], 1, 0);
                            if (--c->r[A2] == 0) break;
                        }
                    }
                }
            }
        }
        BLOCK(0xFF990770u, 5);
        c->r[A3] = gsp_add(c, gsp_sll(c, c->r[A3], 5), DAMAGE_MOD_TABLE, 0);
        c->r[A14] = mov_ld(c, wrestler + PLYR_TYPE, 0);
        gsp_sub(c, c->r[A14], PTYPE_DRONE, 0);
        hit(c->z ? p_target_drone : p_target_player);
        if (!c->z) {
            BLOCK(0xFF990800u, 1);
            c->r[A3] = gsp_add(c, c->r[A3], 0x10, 0);              // the player column
        }
        BLOCK(0xFF990810u, 5);
        c->r[A3] = mov_ld(c, c->r[A3], 0);
        gsp_mpyu(c, A0, A3);
        c->r[A0] = mov(c, c->r[A3]);
        c->r[A0] = gsp_sra(c, c->r[A0], 8);
        pop_regs(c, {A3, A2, A1});
    }

    // The game speed setting scales every change (16.16).
    BLOCK(0xFF990870u, 6);
    c->r[A14] = mov_ld(c, speed_adjustment, 1);
    gsp_mpys(c, A14, A0);
    c->r[A1] = gsp_sra(c, c->r[A1], 16);
    c->r[A0] = mov(c, c->r[A1]);
    mov(c, c->r[A0]);

    // Statistics: the damage the attacker has done.
    if (c->n) {
        BLOCK(0xFF9908F0u, 3);
        c->r[A14] = mov_ld(c, wrestler + WHOHITME, 1);
        gsp_sub(c, attacker, c->r[A14], 0);
        if (c->z) {
            hit(p_stats);
            BLOCK(0xFF990930u, 3);
            c->r[A14] = mov_ld(c, attacker + DAMAGE_GIVEN, 0);
            c->r[A14] = gsp_sub(c, c->r[A14], c->r[A0], 0);
            gsp_st(c, attacker + DAMAGE_GIVEN, 0, c->r[A14]);
        }
    }

    // The new life, kept within 0..LIFE_MAX.
    BLOCK(0xFF990980u, 3);
    c->r[A3] = mov(c, c->r[A0]);
    c->r[A3] = gsp_add(c, c->r[A3], c->r[A4], 0);
    if (!((c->n ^ c->v) || c->z)) {
        hit(p_alive);
        BLOCK(0xFF9909B0u, 2);
        gsp_sub(c, c->r[A3], LIFE_MAX, 0);
        if (!((c->n ^ c->v) || c->z)) {
            hit(p_clamp_max);
            BLOCK(0xFF9909E0u, 2);
            c->r[A3] = mov(c, LIFE_MAX);
        }
    } else {
        // A killing blow. If it was a big hit (20+) that killed by less than 10, leave 5 instead.
        BLOCK(0xFF990A10u, 2);
        gsp_sub(c, c->r[A3], 0xFFFFFFF6u, 0);
        bool spare = !((c->n ^ c->v) || c->z);
        if (spare) {
            BLOCK(0xFF990A40u, 2);
            gsp_sub(c, c->r[A0], 0xFFFFFFECu, 0);
            spare = !(!(c->n ^ c->v) && !c->z);
        }
        if (spare) {
            hit(p_spared);
            BLOCK(0xFF990A70u, 3);
            c->r[A3] = gsp_add(c, c->r[A3], 5, 0);
            c->r[A3] = 5;
        } else {
            // Dead, except in attract mode, where nobody dies.
            hit(p_dead);
            BLOCK(0xFF990AA0u, 3);
            c->r[A3] = 0;
            c->z = 1;
            c->r[A14] = mov_ld(c, pstatus, 0);
            if (c->z) {
                hit(p_attract_alive);
                BLOCK(0xFF990AF0u, 1);
                c->r[A3] = mov(c, LIFE_MAX);
            }
        }
    }

    // #dmg_ok: store the life, note when, and start the danger flash when it falls to 30 or below.
    BLOCK(DMG_OK, 5);
    gsp_st(c, c->r[A5] + PLT_LIFE, 0, c->r[A3]);
    c->r[A14] = mov_ld(c, pcnt, 0);
    gsp_st(c, wrestler + LAST_DAMAGE, 0, c->r[A14]);
    gsp_sub(c, c->r[A4], DANGER_LIFE, 0);                           // cmpi 30,a4 (was above?)
    if (!((c->n ^ c->v) || c->z)) {
        BLOCK(0xFF990BB0u, 2);
        gsp_sub(c, c->r[A3], DANGER_LIFE, 0);                       // cmpi 30,a3 (now at or below?)
        if (!(!(c->n ^ c->v) && !c->z)) {
            // Only without teammates: ck_any_teammates is still the original's. adjust_health_after_teammates
            // continues at its return address.
            hit(p_danger);
            BLOCK(0xFF990BE0u, 2);
            c->r[A0] = mov(c, wrestler);
            return call_original(c, ck_any_teammates, AFTER_TEAMMATES);
        }
    }
    return after_danger_check(c);
}

// The continuation of adjust_health after calla ck_any_teammates (carry set: he has teammates, no flash).
int adjust_health_after_teammates(gsp_t *c)
{
    charge(c, 1);                                                   // AFTER_TEAMMATES (checked by GSP_NATIVE)
    if (!c->c) {
        hit(p_flash);
        return continue_original(c, CREATE_FLASH);                  // CREATE FLASH_PID,flash_obj
    }
    return after_danger_check(c);
}

}  // namespace

// CHECK_COMBO_GO: a8 = wrestler -> flags of (combo meter - the size a combo needs: 16, or 0 with instant combos).
// JRLT after it: no combo yet.
Probe p_ccg_rumble("CHECK_COMBO_GO: royal rumble, player 2 shares player 1's meter");
Probe p_ccg_instant("CHECK_COMBO_GO: instant combos");
constexpr uint32_t CHECK_COMBO_GO = 0xFF98D3B0u, PLYRNUM = 0x580, PLT_COMBO_SIZE = 0x30;

bool check_combo_go(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(CHECK_COMBO_GO, 3);
    c->r[A1] = mov_ld(c, c->r[A8] + PLYRNUM, 0);
    c->r[A14] = mov_ld(c, royal_rumble, 0);
    if (!c->z) {
        LEAF_BLK(0xFF98D410u, 2);
        gsp_sub(c, c->r[A1], 1, 0);
        if (c->z) {
            hit(p_ccg_rumble);
            LEAF_BLK(0xFF98D440u, 1);
            c->r[A1] = 0;
            c->z = 1;
        }
    }
    LEAF_BLK(0xFF98D450u, 5);                                       // #norum0
    c->r[A1] = gsp_sll(c, c->r[A1], PLT_SIZE_SHIFT);
    c->r[A1] = gsp_add(c, c->r[A1], life_data, 0);
    c->r[A14] = mov_ld(c, c->r[A1] + PLT_COMBO_SIZE, 0);
    c->r[A1] = mov_ld(c, instant_combos_on, 0);
    if (c->z) {
        LEAF_BLK(0xFF98D4F0u, 2);
        c->r[A1] = 16;                                              // movk
    } else {
        hit(p_ccg_instant);
        LEAF_BLK(0xFF98D510u, 1);
        c->r[A1] = 0;
        c->z = 1;
    }
    LEAF_BLK(0xFF98D520u, 2);                                       // #combo_check
    gsp_sub(c, c->r[A14], c->r[A1], 0);
    leaf_rets(c);
    return true;
}

// ---- LIFEBAR.ASM ADD_TO_COMBO_COUNT, DCSSOUND.ASM SMALL_BOUNCE ------------------------------------------------------
namespace combo {
constexpr uint32_t ADD_TO_COMBO_COUNT = 0xFF98D540u, SET_FLASHING_COMBO_GOING = 0xFF98DAC0u,
                   WHICH_SIZE_BAR = 0xFF98DCB0u, SMALL_BOUNCE = 0xFF8B5AD0u, SMALL_BOUNCE_SOUNDS = 0xFF8B5C70u;
constexpr uint32_t COMBO_START = 0xB00, MD_SIZE = 0x90, MD_COMBO = 0x70,
                   IANIOFF = 0x20, ISAG = 0x40, ODOFF = 0x220, OSAG = 0x110;
uint32_t meter_data, combo_flash_flag;
Probe p_ac("ADD_TO_COMBO_COUNT"), p_ac_first("ADD_TO_COMBO_COUNT: first time for this move"),
    p_ac_rumble("ADD_TO_COMBO_COUNT: rumble: the first player's meter"),
    p_ac_instant("ADD_TO_COMBO_COUNT: instant combos"), p_ac_full("ADD_TO_COMBO_COUNT: full: start the flashing (original)"),
    p_ac_flashing("ADD_TO_COMBO_COUNT: full, flashing already");
Probe p_sb("SMALL_BOUNCE");
}  // namespace combo

// a7 = the move's bit, a13 = the wrestler: count the move into his side's combo meter (a repeated move adds 1, a new
// one 1 too - "adds first value each time"), and size the meter's bar; full (16, or any with instant combos): the
// flashing (processes: the original's).
bool add_to_combo_count(gsp_t *c, Blocks &blk)
{
    using namespace combo;
    hit(p_ac);
    LEAF_BLK(ADD_TO_COMBO_COUNT, 6);
    c->r[A2] = mov(c, c->r[A7]);
    c->r[A5] = 1;                                                   // movk
    c->r[A3] = 1;
    c->r[A1] = mov_ld(c, c->r[A13] + COMBO_START, 0);
    c->r[A2] &= c->r[A1];
    c->z = c->r[A2] == 0;
    if (c->z) {
        hit(p_ac_first);
        LEAF_BLK(0xFF98D5B0u, 4);
        c->r[A3] = mov(c, c->r[A5]);
        c->r[A1] = mov_ld(c, c->r[A13] + COMBO_START, 0);
        c->r[A1] |= c->r[A7];
        c->z = c->r[A1] == 0;
        gsp_st(c, c->r[A13] + COMBO_START, 0, c->r[A1]);
    }
    LEAF_BLK(0xFF98D610u, 3);                                       // ALREADY_ADDED_ONCE
    push_l(c, c->r[A13]);
    c->r[A14] = mov_ld(c, royal_rumble, 0);
    if (!c->z) {
        LEAF_BLK(0xFF98D660u, 3);
        c->r[A14] = mov_ld(c, c->r[A13] + PLYRNUM, 0);
        gsp_sub(c, c->r[A14], 1, 0);
        if (!is_gt(c)) {
            hit(p_ac_rumble);
            LEAF_BLK(0xFF98D6B0u, 2);
            c->r[A1] = 0;
            c->z = 1;
            if (!call_leaf(c, 0xFF98D6F0u, get_process_ptr)) return false;
            LEAF_BLK(0xFF98D6F0u, 1);
            c->r[A13] = mov(c, c->r[A0]);
        }
    }
    LEAF_BLK(0xFF98D700u, 15);                                      // #norum
    c->r[A1] = mov_ld(c, c->r[A13] + PLYR_SIDE, 0);
    c->r[A11] = mov_ld(c, c->r[A13] + PLYRNUM, 0);
    c->r[A13] = pop_l(c);
    c->r[A9] = mov(c, MD_SIZE);
    gsp_mpyu(c, A1, A9);
    c->r[A9] = gsp_add(c, c->r[A9], meter_data, 0);
    c->r[A8] = mov_ld(c, c->r[A9] + MD_COMBO, 1);
    c->r[A5] = mov(c, c->r[A11]);
    c->r[A5] = gsp_sll(c, c->r[A5], 6);
    c->r[A5] = gsp_add(c, c->r[A5], life_data, 0);
    c->r[A2] = mov_ld(c, c->r[A5] + PLT_COMBO_SIZE, 0);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A3], 0);
    gsp_st(c, c->r[A5] + PLT_COMBO_SIZE, 0, c->r[A2]);
    c->r[A6] = mov_ld(c, instant_combos_on, 0);
    if (!c->z) {
        hit(p_ac_instant);
        LEAF_BLK(0xFF98D8B0u, 2);
        c->r[A6] = 0;
        c->z = 1;
    } else {
        LEAF_BLK(0xFF98D8D0u, 1);                                   // #norm_combos
        c->r[A6] = 16;                                              // movk
    }
    LEAF_BLK(0xFF98D8E0u, 2);                                       // #do_check
    gsp_sub(c, c->r[A2], c->r[A6], 0);
    if (is_ge(c)) {                                                 // SET_FLASHING_COMBO_GOING (a1 = side)
        LEAF_BLK(SET_FLASHING_COMBO_GOING, 5);
        c->r[A0] = mov(c, c->r[A1]);
        c->r[A0] = gsp_sll(c, c->r[A0], 4);
        c->r[A0] = gsp_add(c, c->r[A0], combo_flash_flag, 0);
        c->r[A0] = mov_ld(c, c->r[A0], 0);
        if (!c->z) {                                                // COMBO_ALREADY_STARTED
            hit(p_ac_flashing);
            LEAF_BLK(0xFF98DCA0u, 1);
            leaf_rets(c);
            return true;
        }
        hit(p_ac_full);
        continue_original(c, 0xFF98DB30u);                          // the flashing and its sound (processes)
        return false;
    }
    LEAF_BLK(0xFF98D900u, 6);                                       // the bar for this size
    c->r[A2] = gsp_sll(c, c->r[A2], 5);
    c->r[A2] = gsp_add(c, c->r[A2], WHICH_SIZE_BAR, 0);
    c->r[A0] = mov_ld(c, c->r[A2], 1);
    gsp_st(c, c->r[A8] + ODOFF, 1, gsp_ld(c, c->r[A0] + IANIOFF, 1));
    gsp_st(c, c->r[A8] + OSAG, 1, gsp_ld(c, c->r[A0] + ISAG, 1));
    leaf_rets(c);
    return true;
}

// A small bounce on the mat: one of three sounds at random.
bool small_bounce(gsp_t *c, Blocks &blk)
{
    using namespace combo;
    hit(p_sb);
    LEAF_BLK(SMALL_BOUNCE, 2);
    c->r[A0] = 2;                                                   // movk
    if (!call_leaf(c, 0xFF8B5B10u, rndrng0)) return false;
    LEAF_BLK(0xFF8B5B10u, 4);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A0] = gsp_add(c, c->r[A0], SMALL_BOUNCE_SOUNDS, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    if (!call_leaf(c, 0xFF8B5B90u, triple_sound)) return false;
    LEAF_BLK(0xFF8B5B90u, 1);
    leaf_rets(c);
    return true;
}

bool register_lifebar(const SymbolLookup &sym, std::string &error)
{
    combo::meter_data = need(sym, "meter_data", error);
    combo::combo_flash_flag = need(sym, "COMBO_FLASH_FLAG", error);
    if (error.empty() && (need(sym, "ADD_TO_COMBO_COUNT", error) != combo::ADD_TO_COMBO_COUNT ||
                          need(sym, "SMALL_BOUNCE", error) != combo::SMALL_BOUNCE ||
                          need(sym, "WHICH_SIZE_BAR", error) != combo::WHICH_SIZE_BAR ||
                          need(sym, "SET_FLASHING_COMBO_GOING", error) != combo::SET_FLASHING_COMBO_GOING ||
                          need(sym, "small_bounce_sounds", error) != combo::SMALL_BOUNCE_SOUNDS))
        error = "ADD_TO_COMBO_COUNT / SMALL_BOUNCE moved";
    life_data = need(sym, "life_data", error);
    process_ptrs = need(sym, "process_ptrs", error);
    royal_rumble = need(sym, "royal_rumble", error);
    dam_mult = need(sym, "DAM_MULT", error);
    buddy_mode_on = need(sym, "buddy_mode_on", error);
    pstatus = need(sym, "PSTATUS", error);
    speed_adjustment = need(sym, "speed_adjustment", error);
    pcnt = need(sym, "PCNT", error);
    ck_any_teammates = need(sym, "ck_any_teammates", error);
    actual_plyrnum = need(sym, "__blk314#actual_plyrnum", error);
    instant_combos_on = need(sym, "instant_combos_on", error);
    const uint32_t adjust_entry = need(sym, "adjust_health", error);
    const uint32_t get_health_entry = need(sym, "get_health", error);
    const uint32_t dmg_ok = need(sym, "__blk314#dmg_ok", error);
    const uint32_t already_dead = need(sym, "__blk314#already_dead", error);
    const uint32_t not_dead = need(sym, "__blk314#not_dead", error);
    const uint32_t no_danger = need(sym, "__blk314#no_danger_proc", error);
    const uint32_t table = need(sym, "__blk314#damage_mod_table", error);
    if (!error.empty()) return false;

    // The native code follows the original block by block and goes back to it at fixed addresses: check the routine
    // is where and how it was written against, rather than continue at a wrong address.
    if (adjust_entry != ADJUST_HEALTH || dmg_ok != DMG_OK || already_dead != ALREADY_DEAD || not_dead != NOT_DEAD ||
        no_danger != NO_DANGER || table != DAMAGE_MOD_TABLE) {
        error = "adjust_health is not laid out as expected: the native code does not match this source";
        return false;
    }

    struct {
        uint32_t addr;
        gsp_native_fn fn;
        const char *name;
    } const regs[] = {
        {get_health_entry, get_health, "get_health"},
        {adjust_entry, adjust_health, "adjust_health"},
        {AFTER_TEAMMATES, adjust_health_after_teammates, "adjust_health@after_teammates"},
        {combo::ADD_TO_COMBO_COUNT, leaf_entry<add_to_combo_count>, "ADD_TO_COMBO_COUNT"},
        {combo::SMALL_BOUNCE, leaf_entry<small_bounce>, "SMALL_BOUNCE"},
    };
    for (const auto &r : regs) {
        if (!gsp_native_register(r.addr, 1, r.fn, r.name)) {
            error = std::string("cannot register native ") + r.name;
            return false;
        }
    }
    return register_leaves(sym, error, {{"CHECK_COMBO_GO", CHECK_COMBO_GO, leaf_entry<check_combo_go>}});
}

}  // namespace wwf::native

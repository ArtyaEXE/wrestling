// Leaf routines of the wrestler code (WRESTLE.ASM, WRESTLE2.ASM) and two helpers they lean on (TABLES.ASM
// set_target_offsets, SQUARE.ASM square_root). None of them calls anything, so each is native whole: registered at
// its entry for the original's callers, and callable from native code with call_leaf (native.h).
//
// Block addresses are the original's (gen/c), checked against the symbol table by register_wrestle.
#include "native/native.h"
#include "game/game.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

// Object / wrestler process fields (bit offsets).
constexpr uint32_t OBJ_XPOSINT = 0x110, OBJ_ZPOSINT = 0x150, TGT_XOFF = 0x2A0, TGT_YOFF = 0x2B0, TGT_ZOFF = 0x2C0;
constexpr uint32_t OBJ_ZVEL = 0x310, ROLL_POS = 0x450, Z_BOUND = 0x4A0, WRESTLERNUM = 0x590, PLYRMODE = 0x5C0;
constexpr uint32_t CUR_FRAME = 0x6C0, STICK_VAL_CUR = 0xBC0;
// Multi-part image header and parts (IMGTBL): fields before/after the first part.
constexpr uint32_t IPCOUNT = 0xFFFFFFF0u, ISIZEX = 0x00, IANIOFFX = 0x20, IANIOFFY = 0x30, ICBZ = 0xF0, ICPBZ = 0x70;
// Vertical line tables (vln_*): z range and x per z.
constexpr uint32_t VLN_ZMIN = 0x10, VLN_ZMAX = 0x30, VLN_X = 0x40;
constexpr uint32_t RING_X_CENTER = 0x432, MOVE_UP_DOWN = 3;
constexpr int MOVE_DOWN_BIT = 1;

// Entries and blocks.
constexpr uint32_t CALC_LINE_X = 0xFF832A50u, GET_ROPE_X = 0xFF832950u, GET_MPART_OFFSETS = 0xFF839460u,
                   GET_MPART_XSIZE = 0xFF839660u, DO_ROLL = 0xFF838F50u, TGT_GROUND = 0xFF839880u,
                   SET_TARGET_OFFSETS = 0xFF978510u, SQUARE_ROOT = 0xFF8FC160u;
constexpr uint32_t ROPE_X_RET = 0xFF832A30u;  // get_rope_x: after `callr calc_line_x`
constexpr uint32_t GET_OPP_PLYRMODE = 0xFF82EB10u, GET_OPP_PROCESS = 0xFF82EA90u, GET_PROCESS_PTR = 0xFF829450u,
                   GET_PUNCH_DTIME = 0xFF82D310u, GET_BUT_VAL_CUR = 0xFF83D2E0u, GET_BUT_VAL_DOWN = 0xFF83D760u,
                   GET_STICK_VAL_CUR = 0xFF83D4B0u, GET_STICK_VAL_DOWN = 0xFF83D580u, GET_STICK_VAL_UP = 0xFF83D650u,
                   WRES_GET_BUT_VAL_DOWN = 0xFF83C960u, WRES_GET_STICK_VAL_DOWN = 0xFF83D180u,
                   WRES_GET_STICK_VAL_UP = 0xFF83D230u;
constexpr uint32_t CALC_GROUND_Y = 0xFF83C590u, WRESTLER_VELADD = 0xFF83BF00u, READ_SWITCHES = 0xFF83DB60u;
constexpr uint32_t FACING_DIR = 0x4C0, DRN_BUT = 0x960, DRN_BUTUT = 0x980, DRN_JOY = 0x990, IMMOBILIZE_TIME = 0xAE0,
                   BUT_VAL_CUR = 0xB90, BUT_VAL_DOWN = 0xBA0, BUT_VAL_UP = 0xBB0,
                   STICK_VAL_DOWN = 0xBD0, STICK_VAL_UP = 0xBE0, STICK_REL_CUR = 0xBF0, STICK_REL_NEW = 0xC00;
constexpr uint32_t NUM_WRES = 7;
constexpr uint32_t SCROLL_WORLD = 0xFF8399B0u, SCROLL_BUFFER = 0x140000u, Y_SCALE_MULTIPLIER = 0x3566;
constexpr uint32_t PLYR_SIDE = 0x5B0, I_WILL_DIE = 0xB30, STATUS_FLAGS = 0xB50, SCROLL_Y = 0xD90, MODE_DEAD = 9;
constexpr int B_SCROLL_CTRL = 10, B_ZOMBIE = 3;
constexpr uint32_t CHECK_SECRET_MOVES = 0xFF82FDD0u, SECRET_COND_RET = 0xFF82FED0u;  // + the return of `call a0`
constexpr uint32_t GETUP_TIME = 0x460, MODE_DIZZY = 8, MODE_WAITANIM = 0xC;
constexpr uint32_t CLIMB_TURNBUCKLE = 0xFF8341F0u, OBJ_COLLX1 = 0x1E0, OBJ_COLLX2 = 0x1F0, NEW_FACING_DIR = 0x4D0;
constexpr uint32_t RNDRNG0 = 0xFF80FD40u, HCOUNT = 0xC00001C0u;
constexpr uint32_t BOUNCE_OFF_ROPES = 0xFF830D80u, MOVE_DIR = 0x4B0, RISK = 0x950;
constexpr uint32_t RING_TOP = 0x3FF, MOVE_UP_LEFT = 5, MOVE_UP_RIGHT = 9, MODE_ONTURNBKL = 6, MODE_CLIMBTURNBKL = 0xB, MODE_BOUNCING = 5;
constexpr uint32_t CHANGE_IMAGE = 0xFF82C8F0u, KEEP_ONSCREEN = 0xFF83B990u;
// Object fields (OIMG..OCTRL) and image header fields (ISIZE..ICTRL).
constexpr uint32_t OCTRL = 0xF0, OSAG = 0x110, OSIZE = 0x130, OIMG = 0x170, ODXOFF = 0x220, ODYOFF = 0x230;
constexpr uint32_t ISIZE = 0x00, ISAG = 0x40, ICTRL = 0x60, ROM = 0x07800000u;
constexpr uint32_t MODE_NORMAL = 0, MODE_RUNNING = 1, ONSCREEN_BUFF1 = 0xB9, ONSCREEN_BUFF2 = 0xB9;
constexpr int PLAYER_RIGHT_BIT = 3;
constexpr uint32_t OBJ_XPOS = 0x100, OBJ_YPOS = 0x120, OBJ_ZPOS = 0x140, OBJ_PRIORITY = 0x160, OBJ_XVEL = 0x2D0,
                   OBJ_YVEL = 0x2F0, OBJ_GRAVITY = 0x330, ATTACH_PROC = 0x3E0, INRING = 0x560, GROUND_Y = 0x570,
                   ANIMODE = 0x660, ANICNT = 0x6B0, CLIMBING_THRU = 0x7E0;
constexpr int MODE_NOGRAVITY_BIT = 5, MODE_GHOST_BIT = 11, MODE_WAITHITOPP_BIT = 14;
constexpr uint32_t MAT_Y = 0x3E, INPREGAME2 = 9, MAX_YVEL = 0xFF000000u;
constexpr uint32_t CLOSEST_NUM = 0x3A0, PLYRNUM = 0x580, PLYR_TYPE = 0x5A0, DRN_BUTDT = 0x970, DRN_JOYDT = 0x9A0,
                   DRN_JOYUT = 0x9B0;

uint32_t vln_right_rope, vln_left_rope, roll_table, mode_table, sqroot_tab, process_ptrs, punch_dtime1;
uint32_t vln_right_matedge, vln_left_matedge, halt, gamstate, xflip_table;
uint32_t pstatus, worldtlx, allow_offscrn, ditch_getup_meter_a9;
uint32_t bounce_xoffsets, bounce_anims, rand_seed;
uint32_t wrest_joystat, round_tickcount, face_turnbuckle, climb_anims, set_rotate_anim_addr;
uint32_t in_finish_move, royal_rumble, num_opps, wrestler_x, wrestler_y, wrestler_z, worldtly;
uint32_t but_offs, but_offs2, joy_offs, switches_cur, switches_down, switches_up;

Probe p_line_in("calc_line_x: z on the line"), p_line_out("calc_line_x: z off the line");
Probe p_rope_right("get_rope_x: right rope"), p_rope_left("get_rope_x: left rope");
Probe p_offsets("get_mpart_offsets"), p_offsets_parts("get_mpart_offsets: more parts");
Probe p_xsize("get_mpart_xsize"), p_xsize_parts("get_mpart_xsize: more parts");
Probe p_roll("do_roll: rolls"), p_roll_up("do_roll: rolls up"), p_roll_none("do_roll: no roll");
Probe p_roll_bound("do_roll: held near Z_BOUND"), p_tgt_ground("tgt_ground"), p_targets("set_target_offsets");
Probe p_sqrt("square_root"), p_sqrt_big("square_root: large argument scaled");
Probe p_ground_outside("calc_ground_y: outside the mat edges"), p_ground_mat("calc_ground_y: climbing through: mat");
Probe p_ground_climbing("calc_ground_y: inside, kept");
Probe p_switches_immobile("read_switches: immobilized (none)"), p_switches_drone("read_switches: drone");
Probe p_switches_human("read_switches: human");
Probe p_image_error("change_image: bad image (original logs it)");
Probe p_scroll_2humans("scroll_world: two humans"), p_scroll_1v1("scroll_world: 1 on 1");
Probe p_scroll_alone("scroll_world: no opponent on his side"), p_scroll_1opp("scroll_world: one opponent near");
Probe p_scroll_2opp("scroll_world: two opponents near"), p_scroll_3opp("scroll_world: three opponents near");
Probe p_scroll_rumble("scroll_world: royal rumble"), p_scroll_rumble3("scroll_world: rumble, three alive");
Probe p_scroll_rumble4("scroll_world: rumble, four alive"), p_scroll_attract("scroll_world: attract");
Probe p_scroll_x("scroll_world: x moved"), p_scroll_ctrl("scroll_world: B_SCROLL_CTRL wrestler");
Probe p_secret_changed("check_secret_moves: switches changed this tick"), p_secret_table("check_secret_moves: a table");
struct SecretCond {
    const char *module;
    uint32_t cond, bit, no, rest;  // the condition, its button bit, #no (clrc, rets), the block after the test
};
#include "native/secret_tables.inc"
Probe p_secret_held("check_secret_moves: condition: button not let go"),
    p_secret_released("check_secret_moves: condition: button let go (original)"),
    p_secret_other("check_secret_moves: other condition (original)");
Probe p_secret_match("check_secret_moves: sequence found"), p_secret_move("check_secret_moves: in time: the move");
Probe p_climb_corner("climb_turnbuckle: up into a top corner"), p_climb_taken("climb_turnbuckle: side taken");
Probe p_climb_starts("climb_turnbuckle: climbs (animation: original)");
Probe p_bounce("bounce_off_ropes: bounces (animation: original)"), p_bounce_risk("bounce_off_ropes: arms a high-risk move");
Probe p_wres_human("wres_get_*: human (switches)"), p_wres_drone("wres_get_*: drone (its own field)");

#define LEAF_BLK(addr, n) \
    if (!blk((addr), (n))) return false

}  // namespace





// The wrestler lying on the mat rolls up or down with the stick (not when held within 6 of Z_BOUND): z velocity and
// the rolling image from his roll table. Z set (a0 = 0) if he doesn't roll.


// Target offsets for target area a0 of the wrestler a11 in his current mode (table per mode, per wrestler).

// Integer square root by table: a0 / 32 scaled into the table's 10-bit range, looked up, scaled back.

// ---- process lookups (WRESTLE) -------------------------------------------------------------------------------------

// a13's closest opponent -> a0 = his process.

// a13's closest opponent -> a0 = his PLYRMODE.

// a1 = wrestler number -> a0 = his process (a1 kept).

// a0 = player number -> a0 = ticks since his last punch press.

// ---- controls (WRESTLE2) -------------------------------------------------------------------------------------------
// The switch words: switches_cur (held), switches_down (pressed this tick), switches_up (released). A player's
// stick is 4 bits at joy_offs[player]; his buttons are 3 bits at but_offs[player] and 2 at but_offs2[player] (bits
// 3-4), offsets into the switch words.

namespace {

// get_but_val_cur / get_but_val_down: a0 = player number -> a0 = his 5 button bits (a1 kept; Z from a1, as PULL).

// get_stick_val_*: a0 = player number -> a0 = his 4 stick bits (Z: none).

// wres_get_*: a0 = wrestler process -> a0 = the human's switches (through `leaf`) or the drone's own field.
// Blocks: entry (2), +0x30 (2, ends in the callr), +0x70 (1, return), +0x80 (2, drone).

}  // namespace

namespace {

// The 5 button bits of a player in one switch word: a7 = his but_offs2 offset, a6 = his but_offs offset.
void read_buttons(gsp_t *c, uint32_t switches, uint32_t field)
{
    c->r[A1] = mov(c, c->r[A7]);
    c->r[A1] = gsp_add(c, c->r[A1], switches, 0);
    c->r[A1] = mov_ld(c, c->r[A1], 0);
    c->r[A1] &= 0x18;
    c->z = c->r[A1] == 0;
    c->r[A0] = mov(c, c->r[A6]);
    c->r[A0] = gsp_add(c, c->r[A0], switches, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    c->r[A0] &= 0x07;
    c->z = c->r[A0] == 0;
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A10] + field, 0, c->r[A0]);
}
// The 4 stick bits: a5 = his joy_offs offset.
void read_stick(gsp_t *c, uint32_t switches, uint32_t field)
{
    c->r[A0] = mov(c, c->r[A5]);
    c->r[A0] = gsp_add(c, c->r[A0], switches, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    c->r[A0] &= 0x0F;
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A10] + field, 0, c->r[A0]);
}

}  // namespace

// Once a tick, every wrestler's controls into his process: a human's from the switches, a drone's from its own
// DRN_* fields (its "joystick"), none while immobilized. STICK_REL_* are the stick relative to his facing (mirrored
// through xflip_table when he faces left). Every loop block is an entry (the time slice ends inside).
bool read_switches_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case READ_SWITCHES: break;
    case 0xFF83DBA0u: goto next;
    case 0xFF83E530u: goto rel;
    case 0xFF83E730u: goto skip;
    default: return false;
    }
    LEAF_BLK(READ_SWITCHES, 2);
    c->r[A9] = mov(c, process_ptrs);
    c->r[A11] = NUM_WRES;                                           // movk
    for (;;) {
    next:
        LEAF_BLK(0xFF83DBA0u, 2);
        c->r[A10] = mov_ld(c, c->r[A9], 1);
        c->r[A9] += c->fs[1];
        if (!c->z) {
            LEAF_BLK(0xFF83DBD0u, 2);
            c->r[A14] = mov_ld(c, c->r[A10] + IMMOBILIZE_TIME, 0);
            if (is_p(c)) {
                hit(p_switches_immobile);
                LEAF_BLK(0xFF83DD60u, 10);
                c->r[A14] = 0;
                c->z = 1;
                for (uint32_t f : {BUT_VAL_CUR, BUT_VAL_DOWN, BUT_VAL_UP, STICK_VAL_CUR, STICK_VAL_DOWN, STICK_VAL_UP,
                                   STICK_REL_CUR, STICK_REL_NEW})
                    gsp_st(c, c->r[A10] + f, 0, 0);
            } else {
                LEAF_BLK(0xFF83DC00u, 2);
                c->r[A14] = mov_ld(c, c->r[A10] + PLYR_TYPE, 0);
                if (!c->z) {
                    hit(p_switches_drone);
                    LEAF_BLK(0xFF83DC30u, 7);
                    const uint32_t from[] = {DRN_BUT, DRN_BUTDT, DRN_BUTUT, DRN_JOY, DRN_JOYDT, DRN_JOYUT};
                    const uint32_t to[] = {BUT_VAL_CUR, BUT_VAL_DOWN, BUT_VAL_UP, STICK_VAL_CUR, STICK_VAL_DOWN,
                                           STICK_VAL_UP};
                    for (int k = 0; k < 6; k++)                     // memory to memory: flags kept
                        gsp_st(c, c->r[A10] + to[k], 0, gsp_ld(c, c->r[A10] + from[k], 0));
                } else {
                    hit(p_switches_human);
                    LEAF_BLK(0xFF83DE90u, 57);
                    c->r[A8] = mov_ld(c, c->r[A10] + PLYRNUM, 0);
                    c->r[A1] = mov(c, c->r[A8]);
                    c->r[A1] = gsp_sll(c, c->r[A1], 4);
                    c->r[A0] = mov(c, c->r[A1]);
                    c->r[A0] = gsp_add(c, c->r[A0], joy_offs, 0);
                    c->r[A5] = mov_ld(c, c->r[A0], 0);
                    c->r[A0] = mov(c, c->r[A1]);
                    c->r[A0] = gsp_add(c, c->r[A0], but_offs, 0);
                    c->r[A6] = mov_ld(c, c->r[A0], 0);
                    c->r[A0] = mov(c, c->r[A1]);
                    c->r[A0] = gsp_add(c, c->r[A0], but_offs2, 0);
                    c->r[A7] = mov_ld(c, c->r[A0], 0);
                    read_buttons(c, switches_cur, BUT_VAL_CUR);
                    read_buttons(c, switches_down, BUT_VAL_DOWN);
                    read_buttons(c, switches_up, BUT_VAL_UP);
                    read_stick(c, switches_cur, STICK_VAL_CUR);
                    read_stick(c, switches_down, STICK_VAL_DOWN);
                    read_stick(c, switches_up, STICK_VAL_UP);
                }
                // relative to his facing
            rel:
                LEAF_BLK(0xFF83E530u, 4);
                c->r[A0] = mov_ld(c, c->r[A10] + STICK_VAL_CUR, 0);
                c->r[A14] = mov_ld(c, c->r[A10] + FACING_DIR, 0);
                c->z = !((c->r[A14] >> PLAYER_RIGHT_BIT) & 1);
                if (c->z) {
                    LEAF_BLK(0xFF83E590u, 3);
                    c->r[A0] = gsp_sll(c, c->r[A0], 4);
                    c->r[A0] = gsp_add(c, c->r[A0], xflip_table, 0);
                    c->r[A0] = mov_ld(c, c->r[A0], 0);
                }
                LEAF_BLK(0xFF83E5E0u, 5);
                gsp_st(c, c->r[A10] + STICK_REL_CUR, 0, c->r[A0]);
                c->r[A0] = mov_ld(c, c->r[A10] + STICK_VAL_UP, 0);
                c->r[A1] = mov_ld(c, c->r[A10] + STICK_VAL_DOWN, 0);
                c->r[A0] |= c->r[A1];
                c->z = c->r[A0] == 0;
                if (!c->z) {                                        // the stick changed: STICK_REL_NEW
                    LEAF_BLK(0xFF83E660u, 4);
                    c->r[A0] = mov_ld(c, c->r[A10] + STICK_VAL_CUR, 0);
                    c->r[A14] = mov_ld(c, c->r[A10] + FACING_DIR, 0);
                    c->z = !((c->r[A14] >> PLAYER_RIGHT_BIT) & 1);
                    if (c->z) {
                        LEAF_BLK(0xFF83E6C0u, 3);
                        c->r[A0] = gsp_sll(c, c->r[A0], 4);
                        c->r[A0] = gsp_add(c, c->r[A0], xflip_table, 0);
                        c->r[A0] = mov_ld(c, c->r[A0], 0);
                    }
                }
                LEAF_BLK(0xFF83E710u, 1);
                gsp_st(c, c->r[A10] + STICK_REL_NEW, 0, c->r[A0]);
            }
        }
    skip:
        LEAF_BLK(0xFF83E730u, 1);
        if (--c->r[A11] == 0) break;                                // dsj
    }
    LEAF_BLK(0xFF83E750u, 1);
    leaf_rets(c);
    return true;
}
bool read_switches(gsp_t *c, Blocks &blk) { return read_switches_at(c, blk, READ_SWITCHES); }
template <uint32_t A>
bool read_switches_entry(gsp_t *c, Blocks &blk) { return read_switches_at(c, blk, A); }


// ---- movement (WRESTLE2) -------------------------------------------------------------------------------------------

// a13's ground and ring side from where he stands: draw priority by side; outside the mat edges he is on the
// floor (INRING 1, not in the pre-game); inside them, one climbing through the ropes is put on the mat (INRING 0).

// a8 = object, a0 = image header, a1 = control word: the object shows that image. An image below ROM is a bad
// pointer: the original logs it (ERRORLOG) and returns, so that path is left to it.

// ---- scroll_world (WRESTLE2) ---------------------------------------------------------------------------------------

namespace {

// Positions per wrestler number: wrestler_x / _y / _z are tables of longs; the slot before wrestler_x is a
// "virtual wrestler" (number -1), the average of a group, written here.
constexpr uint32_t WX_X = 0x000, WX_Y = 0x100, WX_Z = 0x200;  // XMINUSX / YMINUSX / ZMINUSX: x, y and z tables

// a5..a7 = the x/y/z of the slot at a0.
void wx_load(gsp_t *c)
{
    c->r[A5] = mov_ld(c, c->r[A0] + WX_X, 1);
    c->r[A6] = mov_ld(c, c->r[A0] + WX_Y, 1);
    c->r[A7] = mov_ld(c, c->r[A0] + WX_Z, 1);
}
// a0 = slot; a5..a7 += its x/y/z.
void wx_add(gsp_t *c, uint32_t slot)
{
    c->r[A0] = mov(c, slot);
    c->r[A14] = mov_ld(c, c->r[A0] + WX_X, 1);
    c->r[A5] = gsp_add(c, c->r[A5], c->r[A14], 0);
    c->r[A14] = mov_ld(c, c->r[A0] + WX_Y, 1);
    c->r[A6] = gsp_add(c, c->r[A6], c->r[A14], 0);
    c->r[A14] = mov_ld(c, c->r[A0] + WX_Z, 1);
    c->r[A7] = gsp_add(c, c->r[A7], c->r[A14], 0);
}
// The virtual wrestler (slot -1) = a5..a7 >> shift.
void wx_store_avg(gsp_t *c, int shift)
{
    c->r[A5] = gsp_sra(c, c->r[A5], shift);
    c->r[A6] = gsp_sra(c, c->r[A6], shift);
    c->r[A7] = gsp_sra(c, c->r[A7], shift);
    c->r[A0] = mov(c, wrestler_x - 0x20);
    gsp_st(c, c->r[A0] + WX_X, 1, c->r[A5]);
    gsp_st(c, c->r[A0] + WX_Y, 1, c->r[A6]);
    gsp_st(c, c->r[A0] + WX_Z, 1, c->r[A7]);
}
// a<reg> = *a<ptr>+ (long), N/Z from the value.
void next_proc(gsp_t *c, int reg, int ptr)
{
    c->r[reg] = mov_ld(c, c->r[ptr], 1);
    c->r[ptr] += c->fs[1];
}

}  // namespace

// The camera: it follows two wrestlers (numbers a2, a3; -1 = the average of a group): the human and his opponent(s),
// both humans, or in the royal rumble the ones still alive. x moves 1/8 of the way to their middle each tick
// (with a dead zone of BUFFER, within the arena's limits); y follows their height and anyone flagged for it
// (B_SCROLL_CTRL) 1/4 of the way, down to a limit. Not during a finishing move or while halted.
bool scroll_world(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SCROLL_WORLD, 3);
    push_regs(c, {A8, A9, A10, A11});
    c->r[A0] = mov_ld(c, in_finish_move, 0);
    if (!c->z) goto x;
    LEAF_BLK(0xFF839A20u, 2);
    c->r[A0] = mov_ld(c, halt, 0);
    if (!c->z) goto x;
    LEAF_BLK(0xFF839A70u, 2);
    c->r[A14] = mov_ld(c, royal_rumble, 0);
    if (!c->z) goto rumble;
    LEAF_BLK(0xFF839AB0u, 2);
    c->r[A0] = mov_ld(c, pstatus, 0);
    if (c->z) goto no_humans;
    LEAF_BLK(0xFF839B00u, 2);
    gsp_sub(c, c->r[A0], 3, 0);
    if (!c->z) goto one_human;
    hit(p_scroll_2humans);                                          // both humans: wrestlers 0 and 1
    LEAF_BLK(0xFF839B30u, 3);
    c->r[A2] = 0;
    c->z = 1;
    c->r[A3] = 1;                                                   // movk
    goto indices_set;

one_human:                                                          // a8 = the human
    LEAF_BLK(0xFF839B70u, 8);
    c->r[A8] = mov(c, c->r[A0]);
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    c->r[A8] = gsp_sll(c, c->r[A8], 5);
    c->r[A8] = gsp_add(c, c->r[A8], process_ptrs, 0);
    c->r[A8] = mov_ld(c, c->r[A8], 1);
    c->r[A14] = mov_ld(c, num_opps, 0);
    c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
    if (!c->z) goto one_v_many;
    hit(p_scroll_1v1);
    LEAF_BLK(0xFF839C30u, 3);
    c->r[A2] = mov_ld(c, c->r[A8] + PLYRNUM, 0);
    c->r[A3] = 2;                                                   // movk: the opponent's slot
    goto indices_set;

one_v_many:                                                         // a4 = live opponents on his side of the ropes
    LEAF_BLK(0xFF839C80u, 5);
    c->r[A0] = NUM_WRES - 2;                                        // movk
    c->r[A1] = mov(c, process_ptrs + 0x40);
    c->r[A2] = mov_ld(c, c->r[A8] + PLYR_SIDE, 0);
    c->r[A5] = mov_ld(c, c->r[A8] + INRING, 0);
    c->r[A4] = 0;
    c->z = 1;
    do {
        LEAF_BLK(0xFF839D10u, 2);
        next_proc(c, A3, A1);
        if (c->z) break;
        LEAF_BLK(0xFF839D30u, 3);
        c->r[A14] = mov_ld(c, c->r[A3] + PLYRMODE, 0);
        gsp_sub(c, c->r[A14], MODE_DEAD, 0);
        if (!c->z) {
            LEAF_BLK(0xFF839D80u, 3);
            c->r[A14] = mov_ld(c, c->r[A3] + PLYR_SIDE, 0);
            gsp_sub(c, c->r[A14], c->r[A2], 0);
            if (!c->z) {
                LEAF_BLK(0xFF839DC0u, 3);
                c->r[A14] = mov_ld(c, c->r[A3] + INRING, 0);
                gsp_sub(c, c->r[A14], c->r[A5], 0);
                if (c->z) {
                    LEAF_BLK(0xFF839E00u, 1);
                    c->r[A4] = gsp_add(c, c->r[A4], 1, 0);
                }
            }
        }
        LEAF_BLK(0xFF839E10u, 1);
    } while (--c->r[A0] != 0);                                      // dsj
    LEAF_BLK(0xFF839E20u, 2);
    c->r[A4] = gsp_sub(c, c->r[A4], 1, 0);
    if (c->n) {                                                     // none: the human alone
        hit(p_scroll_alone);
        LEAF_BLK(0xFF83AF80u, 3);
        c->r[A2] = mov_ld(c, c->r[A8] + PLYRNUM, 0);
        c->r[A3] = mov(c, c->r[A2]);
        goto indices_set;
    }
    LEAF_BLK(0xFF839E50u, 1);
    if (c->z) {                                                     // one: him and his closest
        hit(p_scroll_1opp);
        LEAF_BLK(0xFF83AF30u, 3);
        c->r[A2] = mov_ld(c, c->r[A8] + PLYRNUM, 0);
        c->r[A3] = mov_ld(c, c->r[A8] + CLOSEST_NUM, 0);
        goto indices_set;
    }
    LEAF_BLK(0xFF839E70u, 2);
    c->r[A4] = gsp_sub(c, c->r[A4], 1, 0);
    if (c->z) {                                                     // two: him and their average
        hit(p_scroll_2opp);
        LEAF_BLK(0xFF83ABE0u, 7);
        for (int r : {A5, A6, A7}) c->r[r] = 0;
        c->z = 1;
        c->r[A9] = NUM_WRES - 2;                                    // movk
        c->r[A1] = mov(c, process_ptrs + 0x40);
        c->r[A2] = mov_ld(c, c->r[A8] + PLYR_SIDE, 0);
        c->r[A11] = mov_ld(c, c->r[A8] + INRING, 0);
        do {
            LEAF_BLK(0xFF83AC90u, 2);
            next_proc(c, A0, A1);
            if (c->z) break;
            LEAF_BLK(0xFF83ACB0u, 3);
            c->r[A14] = mov_ld(c, c->r[A0] + PLYRMODE, 0);
            gsp_sub(c, c->r[A14], MODE_DEAD, 0);
            if (!c->z) {
                LEAF_BLK(0xFF83AD00u, 3);
                c->r[A14] = mov_ld(c, c->r[A0] + PLYR_SIDE, 0);
                gsp_sub(c, c->r[A2], c->r[A14], 0);
                if (!c->z) {
                    LEAF_BLK(0xFF83AD40u, 3);
                    c->r[A14] = mov_ld(c, c->r[A0] + INRING, 0);
                    gsp_sub(c, c->r[A11], c->r[A14], 0);
                    if (c->z) {
                        LEAF_BLK(0xFF83AD80u, 6);
                        c->r[A14] = mov_ld(c, c->r[A0] + OBJ_XPOS, 1);
                        c->r[A5] = gsp_add(c, c->r[A5], c->r[A14], 0);
                        c->r[A14] = mov_ld(c, c->r[A0] + OBJ_YPOS, 1);
                        c->r[A6] = gsp_add(c, c->r[A6], c->r[A14], 0);
                        c->r[A14] = mov_ld(c, c->r[A0] + OBJ_ZPOS, 1);
                        c->r[A7] = gsp_add(c, c->r[A7], c->r[A14], 0);
                    }
                }
            }
            LEAF_BLK(0xFF83AE10u, 1);
        } while (--c->r[A9] != 0);                                  // dsj
        LEAF_BLK(0xFF83AE20u, 10);
        wx_store_avg(c, 1);
        c->r[A2] = mov_ld(c, c->r[A8] + PLYRNUM, 0);
        c->r[A3] = mov(c, 0xFFFFFFFFu);
        goto indices_set;
    }
    hit(p_scroll_3opp);                                             // three: his closest and slots 2..4
    LEAF_BLK(0xFF839EA0u, 1);
    LEAF_BLK(0xFF83A7D0u, 37);
    c->r[A0] = mov_ld(c, c->r[A8] + CLOSEST_NUM, 0);
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A0] = gsp_add(c, c->r[A0], wrestler_x, 0);
    wx_load(c);
    wx_add(c, wrestler_x + 0x40);
    wx_add(c, wrestler_x + 0x60);
    wx_add(c, wrestler_x + 0x80);
    wx_store_avg(c, 2);
    c->r[A2] = mov_ld(c, c->r[A8] + PLYRNUM, 0);
    c->r[A3] = mov(c, 0xFFFFFFFFu);
    goto indices_set;

rumble:                                                             // the live ones of slots 0..3 (a4 = the last)
    hit(p_scroll_rumble);
    LEAF_BLK(0xFF839EC0u, 7);
    c->r[A0] = mov(c, process_ptrs);
    c->r[A1] = 4;                                                   // movk
    for (int r : {A3, A4, A5, A6, A7}) c->r[r] = 0;
    c->z = 1;
    do {
        LEAF_BLK(0xFF839F50u, 4);
        next_proc(c, A2, A0);
        c->r[A14] = mov_ld(c, c->r[A2] + PLYRMODE, 0);
        gsp_sub(c, c->r[A14], MODE_DEAD, 0);
        if (!c->z) {
            LEAF_BLK(0xFF839FB0u, 2);
            c->r[A14] = mov_ld(c, c->r[A2] + I_WILL_DIE, 0);
            if (c->z) {
                LEAF_BLK(0xFF839FE0u, 5);
                c->r[A3] = gsp_add(c, c->r[A3], 1, 0);
                c->r[A7] = mov(c, c->r[A6]);
                c->r[A6] = mov(c, c->r[A5]);
                c->r[A5] = mov(c, c->r[A4]);
                c->r[A4] = mov_ld(c, c->r[A2] + PLYRNUM, 0);
            }
        }
        LEAF_BLK(0xFF83A040u, 1);
    } while (--c->r[A1] != 0);                                      // dsj
    LEAF_BLK(0xFF83A050u, 2);
    c->r[A3] = gsp_sub(c, c->r[A3], 1, 0);
    if (c->n) {                                                     // none alive
        LEAF_BLK(0xFF83A0C0u, 3);
        c->r[A2] = 0;
        c->z = 1;
        c->r[A3] = 1;                                               // movk
        goto indices_set;
    }
    LEAF_BLK(0xFF83A070u, 1);
    if (c->z) {                                                     // one
        LEAF_BLK(0xFF83A100u, 3);
        c->r[A2] = mov(c, c->r[A4]);
        c->r[A3] = mov(c, c->r[A4]);
        goto indices_set;
    }
    LEAF_BLK(0xFF83A080u, 2);
    c->r[A3] = gsp_sub(c, c->r[A3], 2, 0);
    if (c->n) {                                                     // two
        LEAF_BLK(0xFF83A140u, 3);
        c->r[A2] = mov(c, c->r[A4]);
        c->r[A3] = mov(c, c->r[A5]);
        goto indices_set;
    }
    LEAF_BLK(0xFF83A0A0u, 1);
    if (c->z) {                                                     // three: the average of slots 0, 1 and the last
        hit(p_scroll_rumble3);
        LEAF_BLK(0xFF83A180u, 21);
        c->r[A0] = mov(c, wrestler_x);
        wx_load(c);
        wx_add(c, wrestler_x + 0x20);
        wx_store_avg(c, 1);
        c->r[A2] = mov(c, 0xFFFFFFFFu);
        c->r[A3] = mov(c, c->r[A4]);
        goto indices_set;
    }
    hit(p_scroll_rumble4);                                          // four: the average of all
    LEAF_BLK(0xFF83A0B0u, 1);
    LEAF_BLK(0xFF83A3E0u, 35);
    c->r[A0] = mov(c, wrestler_x);
    wx_load(c);
    wx_add(c, wrestler_x + 0x20);
    wx_add(c, wrestler_x + 0x40);
    wx_add(c, wrestler_x + 0x60);
    wx_store_avg(c, 2);
    c->r[A2] = mov(c, 0xFFFFFFFFu);
    c->r[A3] = mov(c, 0xFFFFFFFFu);
    goto indices_set;

no_humans:                                                          // attract: the first live one and his closest
    hit(p_scroll_attract);
    LEAF_BLK(0xFF83AFC0u, 2);
    c->r[A0] = NUM_WRES;                                            // movk
    c->r[A1] = mov(c, process_ptrs);
    do {
        LEAF_BLK(0xFF83B000u, 2);
        next_proc(c, A2, A1);
        if (!c->z) {
            LEAF_BLK(0xFF83B020u, 3);
            c->r[A14] = mov_ld(c, c->r[A2] + PLYRMODE, 0);
            gsp_sub(c, c->r[A14], MODE_DEAD, 0);
            if (!c->z) {
                LEAF_BLK(0xFF83B070u, 3);
                c->r[A3] = mov_ld(c, c->r[A2] + CLOSEST_NUM, 0);
                c->r[A2] = mov_ld(c, c->r[A2] + PLYRNUM, 0);
                goto indices_set;
            }
        }
        LEAF_BLK(0xFF83B0C0u, 1);
    } while (--c->r[A0] != 0);                                      // dsj
    LEAF_BLK(0xFF83B0D0u, 2);
    c->r[A2] = 2;                                                   // movk
    c->r[A3] = 3;

indices_set:                                                        // a0/a10/a8 = a2's x/y/z, a1/a11/a9 = a3's
    LEAF_BLK(0xFF83B0F0u, 18);
    c->r[A0] = mov(c, c->r[A2]);
    c->r[A10] = mov(c, c->r[A2]);
    c->r[A8] = mov(c, c->r[A2]);
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A10] = gsp_sll(c, c->r[A10], 5);
    c->r[A8] = gsp_sll(c, c->r[A8], 5);
    c->r[A0] = gsp_add(c, c->r[A0], wrestler_x, 0);
    c->r[A10] = gsp_add(c, c->r[A10], wrestler_y, 0);
    c->r[A8] = gsp_add(c, c->r[A8], wrestler_z, 0);
    c->r[A1] = mov(c, c->r[A3]);
    c->r[A11] = mov(c, c->r[A3]);
    c->r[A9] = mov(c, c->r[A3]);
    c->r[A1] = gsp_sll(c, c->r[A1], 5);
    c->r[A11] = gsp_sll(c, c->r[A11], 5);
    c->r[A9] = gsp_sll(c, c->r[A9], 5);
    c->r[A1] = gsp_add(c, c->r[A1], wrestler_x, 0);
    c->r[A11] = gsp_add(c, c->r[A11], wrestler_y, 0);
    c->r[A9] = gsp_add(c, c->r[A9], wrestler_z, 0);
    // x: 1/8 of the way to their middle (minus the half screen) beyond the dead zone, within the arena
    LEAF_BLK(0xFF83B2D0u, 8);
    c->r[A0] = mov_ld(c, c->r[A0], 1);
    c->r[A1] = mov_ld(c, c->r[A1], 1);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    c->r[A1] = gsp_sra(c, c->r[A1], 1);
    c->r[A1] = gsp_sub(c, c->r[A1], 200u << 16, 0);
    c->r[A2] = mov_ld(c, worldtlx, 1);
    c->r[A1] = gsp_sub(c, c->r[A1], c->r[A2], 0);
    if (is_p(c)) {
        LEAF_BLK(0xFF83B3E0u, 2);
        c->r[A1] = gsp_sub(c, c->r[A1], SCROLL_BUFFER, 0);
        if (c->n) goto wide;
    } else {
        LEAF_BLK(0xFF83B390u, 2);
        c->r[A1] = gsp_add(c, c->r[A1], SCROLL_BUFFER, 0);
        if (is_p(c)) goto wide;
        LEAF_BLK(0xFF83B3D0u, 1);
    }
    LEAF_BLK(0xFF83B420u, 4);
    c->r[A1] = gsp_sra(c, c->r[A1], 3);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A1], 0);
    gsp_sub(c, c->r[A2], 0x12Fu << 16, 0);
    if (is_lt(c)) goto wide;
    LEAF_BLK(0xFF83B480u, 2);
    gsp_sub(c, c->r[A2], 0x648u << 16, 0);
    if (is_gt(c)) goto wide;
    hit(p_scroll_x);
    LEAF_BLK(0xFF83B4C0u, 1);
    gsp_st(c, worldtlx, 1, c->r[A2]);
wide:                                                               // y: their middle, raised for anyone flagged
    LEAF_BLK(0xFF83B4F0u, 15);
    c->r[A0] = mov_ld(c, c->r[A8], 1);
    c->r[A1] = mov_ld(c, c->r[A9], 1);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    c->r[A1] = gsp_sra(c, c->r[A1], 17);
    c->r[A0] = mov(c, Y_SCALE_MULTIPLIER);
    gsp_mpys(c, A0, A1);
    c->r[A2] = mov(c, c->r[A1]);
    c->r[A0] = mov_ld(c, c->r[A10], 1);
    c->r[A1] = mov_ld(c, c->r[A11], 1);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    c->r[A1] = gsp_sra(c, c->r[A1], 1);
    c->r[A2] = gsp_sub(c, c->r[A2], c->r[A1], 0);
    c->r[A2] = gsp_sub(c, c->r[A2], 0xD8u << 16, 0);
    c->r[A0] = mov(c, process_ptrs);
    c->r[A9] = NUM_WRES;                                            // movk
    do {
        LEAF_BLK(0xFF83B630u, 2);
        next_proc(c, A3, A0);
        if (c->z) goto nxt4;
        LEAF_BLK(0xFF83B650u, 3);
        c->r[A14] = mov_ld(c, c->r[A3] + STATUS_FLAGS, 0);
        c->z = !((c->r[A14] >> B_SCROLL_CTRL) & 1);
        if (c->z) goto nxt4;
        hit(p_scroll_ctrl);
        LEAF_BLK(0xFF83B690u, 5);
        c->r[A1] = mov_ld(c, c->r[A3] + OBJ_XPOS, 1);
        c->r[A14] = mov_ld(c, worldtlx, 1);
        c->r[A14] = gsp_sub(c, c->r[A14], 60u << 16, 0);
        gsp_sub(c, c->r[A1], c->r[A14], 0);
        if (is_lt(c)) goto nxt4;
        LEAF_BLK(0xFF83B730u, 3);
        c->r[A14] = gsp_add(c, c->r[A14], (400u + 120u) << 16, 0);
        gsp_sub(c, c->r[A1], c->r[A14], 0);
        if (is_gt(c)) goto nxt4;
        LEAF_BLK(0xFF83B780u, 10);
        c->r[A1] = mov_ld(c, c->r[A3] + OBJ_ZPOSINT, 0);
        c->r[A14] = mov(c, Y_SCALE_MULTIPLIER);
        gsp_mpys(c, A14, A1);
        c->r[A14] = mov_ld(c, c->r[A3] + OBJ_YPOS, 1);
        c->r[A1] = gsp_sub(c, c->r[A1], c->r[A14], 0);
        c->r[A14] = mov_ld(c, c->r[A3] + SCROLL_Y, 0);
        c->r[A14] = gsp_sla(c, c->r[A14], 16);
        c->r[A1] = gsp_sub(c, c->r[A1], c->r[A14], 0);
        gsp_sub(c, c->r[A1], c->r[A2], 0);
        if (is_ge(c)) goto nxt4;
        LEAF_BLK(0xFF83B860u, 1);
        c->r[A2] = mov(c, c->r[A1]);
    nxt4:
        LEAF_BLK(0xFF83B870u, 1);
    } while (--c->r[A9] != 0);                                      // dsj
    LEAF_BLK(0xFF83B890u, 6);
    c->r[A1] = mov_ld(c, worldtly, 1);
    c->r[A2] = gsp_sub(c, c->r[A2], c->r[A1], 0);
    c->r[A2] = gsp_sra(c, c->r[A2], 2);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A2], 0);
    gsp_sub(c, c->r[A1], 0x97u << 16, 0);
    if (!is_gt(c)) {
        LEAF_BLK(0xFF83B930u, 1);
        gsp_st(c, worldtly, 1, c->r[A1]);
    }
x:
    LEAF_BLK(0xFF83B960u, 2);
    pop_regs(c, {A11, A10, A9, A8});
    leaf_rets(c);
    return true;
}

// ---- check_secret_moves (WRESTLE) ----------------------------------------------------------------------------------
// a11 = the wrestler's secret move list: a condition routine, then tables of joystick sequences, 0-terminated. Not
// while immobilized, dizzy, waiting for an animation or getting up. The condition is the original's (`call a0`,
// carry set: no); it returns to the native continuation, which matches the tables against the player's recent
// switch history (wrest_joystat, 8 entries of time:switches) only on a tick his switches changed. A sequence fully
// matched in time jumps to its move (`jump a0`).

namespace {

bool secret_moves_tail(gsp_t *c, Blocks &blk)
{
    if (c->c) goto done;
    LEAF_BLK(0xFF82FEE0u, 7);
    c->r[A10] = mov_ld(c, c->r[A13] + PLYRNUM, 0);
    c->r[A10] = gsp_sll(c, c->r[A10], 9);
    c->r[A10] = gsp_add(c, c->r[A10], wrest_joystat, 0);
    c->r[A0] = mov_ld(c, c->r[A10] + 0x10, 0);                      // when his switches last changed
    c->r[A1] = mov_ld(c, round_tickcount, 0);
    gsp_sub(c, c->r[A1], c->r[A0], 0);
    if (!c->z) goto done;
    hit(p_secret_changed);
    for (;;) {                                                      // #next_table
        LEAF_BLK(0xFF82FFD0u, 2);
        c->r[A2] = mov_ld(c, c->r[A11], 1);
        c->r[A11] += c->fs[1];
        if (c->z) goto done;
        LEAF_BLK(0xFF82FFF0u, 8);
        c->r[A9] = mov(c, c->r[A10]);
        c->r[A3] = 8;                                               // movk
        c->r[A0] = mov_ld(c, c->r[A2], 0);
        c->r[A1] = mov_ld(c, c->r[A2] + 0x10, 0);
        c->r[A14] = mov_ld(c, c->r[A9], 1);
        c->r[A14] &= 0xFFFF;
        c->z = c->r[A14] == 0;
        c->r[A14] &= ~c->r[A1];
        c->z = c->r[A14] == 0;
        if (c->z) continue;
        hit(p_secret_table);
        for (;;) {                                                  // #loop: the next step of the sequence
            LEAF_BLK(0xFF8300A0u, 2);
            c->r[A0] = mov_ld(c, c->r[A2], 0);
            c->r[A2] += c->fs[0];
            if (c->n) {                                             // #match: all steps found
                hit(p_secret_match);
                LEAF_BLK(0xFF8301A0u, 3);
                c->r[A14] = mov_ld(c, c->r[A13] + STATUS_FLAGS, 0);
                c->z = !((c->r[A14] >> B_ZOMBIE) & 1);
                if (!c->z) goto done;
                LEAF_BLK(0xFF8301E0u, 6);
                c->r[A0] &= 0x7FFF;
                c->z = c->r[A0] == 0;
                c->r[A1] = mov_ld(c, round_tickcount, 0);
                c->r[A1] &= 0xFFFF;
                c->z = c->r[A1] == 0;
                c->r[A1] = gsp_sub(c, c->r[A1], c->r[A7], 0);
                gsp_sub(c, c->r[A1], c->r[A0], 0);
                if (is_gt(c)) break;                                // too slow: #failed
                hit(p_secret_move);
                LEAF_BLK(0xFF8302A0u, 2);
                c->r[A0] = mov_ld(c, c->r[A2], 1);
                c->pc = c->r[A0];                                   // jump a0: the move
                return false;                                       // handed over (call_leaf contract)
            }
            LEAF_BLK(0xFF8300C0u, 1);
            c->r[A1] = mov_ld(c, c->r[A2], 0);
            c->r[A2] += c->fs[0];
            do {                                                    // #skip: history entries masked out
                LEAF_BLK(0xFF8300D0u, 6);
                c->r[A7] = mov_ld(c, c->r[A9], 1);
                c->r[A9] += c->fs[1];
                c->r[A8] = mov(c, c->r[A7]);
                c->r[A7] = gsp_srl(c, c->r[A7], 16);
                c->r[A8] &= 0xFFFF;
                c->z = c->r[A8] == 0;
                c->r[A8] &= ~c->r[A1];
                c->z = c->r[A8] == 0;
            } while (c->z && --c->r[A3] != 0);                      // dsjeq
            LEAF_BLK(0xFF830160u, 2);
            gsp_sub(c, c->r[A8], c->r[A0], 0);
            if (!c->z) break;                                       // #failed
        }
        LEAF_BLK(0xFF830180u, 1);                                   // #failed: jruc #next_table
    }
done:
    LEAF_BLK(0xFF830190u, 1);
    leaf_rets(c);
    return true;
}

}  // namespace

// After the button was let go: how long it was held (get_<button>_dtime, through the dispatcher), long enough
// (the threshold) -> the move (the original); else #no (clrc, rets) and on with the list natively. The same shape
// in all eight modules (tools/secret.py's conditions): {rest, the dtime routine's label, threshold}.
struct SecretHeld {
    uint32_t rest;
    const char *dtime;
    uint32_t threshold, no;
    uint32_t dtime_addr;
};
SecretHeld secret_held[] = {
    {0xFF9F5F40u, "get_punch_dtime", 85, 0xFF9F6000u, 0},  {0xFFA09500u, "get_powerp_dtime", 100, 0xFFA095C0u, 0},
    {0xFFA1DE50u, "get_punch_dtime", 100, 0xFFA1DF10u, 0}, {0xFFA4D710u, "get_punch_dtime", 100, 0xFFA4D7D0u, 0},
    {0xFFA38680u, "get_powerk_dtime", 85, 0xFFA38740u, 0}, {0xFFA63A60u, "get_powerk_dtime", 85, 0xFFA63B20u, 0},
    {0xFFA7B4A0u, "get_punch_dtime", 110, 0xFFA7B560u, 0}, {0xFFA94650u, "get_punch_dtime", 85, 0xFFA94740u, 0},
};
Probe p_secret_short("check_secret_moves: let go, held too short");

bool check_secret_moves(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(CHECK_SECRET_MOVES, 2);
    c->r[A14] = mov_ld(c, c->r[A13] + IMMOBILIZE_TIME, 0);
    if (!c->z) goto done;
    LEAF_BLK(0xFF82FE00u, 3);
    c->r[A14] = mov_ld(c, c->r[A13] + PLYRMODE, 0);
    gsp_sub(c, c->r[A14], MODE_DIZZY, 0);
    if (c->z) goto done;
    LEAF_BLK(0xFF82FE50u, 2);
    gsp_sub(c, c->r[A14], MODE_WAITANIM, 0);
    if (c->z) goto done;
    LEAF_BLK(0xFF82FE80u, 2);
    c->r[A14] = mov_ld(c, c->r[A13] + GETUP_TIME, 0);
    if (!c->z) goto done;
    LEAF_BLK(0xFF82FEB0u, 2);
    c->r[A0] = mov_ld(c, c->r[A11], 1);
    c->r[A11] += c->fs[1];
    gsp_push(c, SECRET_COND_RET);                                   // call a0: the wrestler's condition
    for (const SecretCond &s : secret_conds) {
        if (s.cond != c->r[A0]) continue;
        // `move *a13(BUT_VAL_UP),a0 / btst BIT,a0 / jrz #no`: not let go this tick -> #no: clrc, rets
        LEAF_BLK(s.cond, 3);
        c->r[A0] = mov_ld(c, c->r[A13] + BUT_VAL_UP, 0);
        c->z = !((c->r[A0] >> s.bit) & 1);
        if (!c->z) {
            hit(p_secret_released);
            for (const SecretHeld &h : secret_held)
                if (h.rest == s.rest && h.dtime_addr) {
                    LEAF_BLK(h.rest, 2);
                    c->r[A0] = mov_ld(c, c->r[A13] + PLYRNUM, 0);
                    call_original(c, h.dtime_addr, h.rest + 0x50);  // calla get_<button>_dtime
                    return false;
                }
            continue_original(c, s.rest);                           // held long enough? the move (the original's)
            return false;
        }
        hit(p_secret_held);
        LEAF_BLK(s.no, 2);
        c->c = 0;
        leaf_rets(c);
        LEAF_BLK(SECRET_COND_RET, 1);                               // jrc #done
        return secret_moves_tail(c, blk);
    }
    hit(p_secret_other);
    c->pc = c->r[A0];                                               // -> after_secret_condition
    return false;
done:
    LEAF_BLK(0xFF830190u, 1);
    leaf_rets(c);
    return true;
}

template <int I>
bool secret_held_after(gsp_t *c, Blocks &blk)
{
    const SecretHeld &h = secret_held[I];
    LEAF_BLK(h.rest + 0x50, 2);
    gsp_sub(c, c->r[A0], h.threshold, 0);
    if (!is_lt(c)) {
        continue_original(c, h.rest + 0x80);                        // the move (the original)
        return false;
    }
    hit(p_secret_short);
    LEAF_BLK(h.no, 2);                                              // #no: clrc, rets
    c->c = 0;
    leaf_rets(c);
    LEAF_BLK(SECRET_COND_RET, 1);                                   // jrc #done
    return secret_moves_tail(c, blk);
}

namespace {

int after_secret_condition(gsp_t *c)
{
    Blocks blk{c};
    blk(SECRET_COND_RET, 1);                                        // jrc #done
    secret_moves_tail(c, blk);
    return 1;
}

}  // namespace

// ---- climb_turnbuckle (WRESTLE2) -----------------------------------------------------------------------------------
// a0 = stick. Pushing up-left / up-right into a top corner at the ropes (in the ring, nobody on a turnbuckle on that
// side) starts the climb: carry set. The climb itself (turn, climbing animation: set_rotate_anim, change_anim1a)
// is the original's - the native code gives up there. Otherwise carry clear.
namespace {

// SETMODE mode (PUSH a0; unless dead, PLYRMODE = mode; PULL a0): blocks at `at` (4), at+0x60 (2), `done`.

// climb_turnbuckle after change_anim1a: SETMODE CLIMBTURNBKL, carry set (climbing).

// bounce_off_ropes after change_anim1a: SETMODE BOUNCING.

}  // namespace


// ---- bounce_off_ropes (WRESTLE) ------------------------------------------------------------------------------------
// A runner in the ring whose box reaches the rope ahead (closer by his bounce_xoffsets) bounces off it: the first
// bounce of a standing one arms a high-risk move (RISK = 60). The bounce animation (change_anim1a) and its
// SETMODE are the original's.

// ---- WRESTLE.ASM keep_attached / master_keep_attached -------------------------------------------------------------
// Attached wrestlers (holds, carries): the slave follows the master's position plus the ATTACH_*OFF offsets (x
// mirrored by the master's facing). Z=1 (from the first load) if not attached, else the flags of the last add.
namespace {
constexpr uint32_t KEEP_ATTACHED = 0xFF82E810u, MASTER_KEEP_ATTACHED = 0xFF82E420u;
constexpr uint32_t ATTACH_XOFF = 0x3B0, ATTACH_YOFF = 0x3C0, ATTACH_ZOFF = 0x3D0;
constexpr int MOVE_RIGHT_BIT = 3;
Probe p_ka("keep_attached: attached"), p_ka_no("keep_attached: not attached"), p_ka_neg("keep_attached: facing left");
Probe p_mka("master_keep_attached: attached"), p_mka_no("master_keep_attached: not attached");
Probe p_mka_gnd("master_keep_attached: slave on the ground"), p_mka_climb("master_keep_attached: lifted to the new floor");
Probe p_mka_neg("master_keep_attached: facing left");
}  // namespace

// a13 = slave: put him where his master (ATTACH_PROC) holds him.

// a13 = master: put the one attached to him (a10 = ATTACH_PROC) where he holds him; a slave on the ground (and not
// a ghost) lifts the master to stay at or above the slave's y less the offset.

// ---- WRESTLE.ASM ck_ignore -----------------------------------------------------------------------------------------
// Carry set (ignore the button) if he moves away from the way he faces (mv_tbl: the MOVE_DIR bit per NEW_FACING_DIR).
namespace {
constexpr uint32_t CK_IGNORE = 0xFF833730u, CK_MV_TBL = 0xFF833820u;
Probe p_ck_ignore("ck_ignore: moving away: ignore"), p_ck_allow("ck_ignore: allowed");
}  // namespace


// ---- WRESTLE.ASM execute_walk and its helpers --------------------------------------------------------------------
// execute_walk: a step sound every 32 ticks while walking (WALK_SOUND: the original's; native again at NO_SOUND_CALL),
// nothing while turning (INTURN: a stick at rest clears the velocities), else the MOVE_DIR's walk handler: flip the
// image to the side walked, the direction (down-left / down-right: down blocked -> sideways), set_velocities (the
// wrestler's walk speed table; slower walking backwards, other speed by a downed opponent) and change_walk_anim (the
// torso and leg animations by facing and direction); a stick at rest: stand (set_rotate_anim, change_anim1).
namespace walk {
constexpr uint32_t EXECUTE_WALK = 0xFF831390u, NO_SOUND_CALL = 0xFF831460u, WALK_SOUND = 0xFF8B6F20u,
                   WALK_TABLE = 0xFF831620u, WALK_RETS = 0xFF831590u, CONVERT_FACING = 0xFF82EBB0u,
                   CONVERT_TABLE = 0xFF82EC10u, SET_VELOCITIES = 0xFF832010u, VELOCITY_TABLES = 0xFF832430u,
                   CHANGE_WALK_ANIM = 0xFF8302C0u, TORSO_ANIMS = 0xFF8307E0u, LEG_ANIMS = 0xFF830920u,
                   SET_ROTATE_ANIM = 0xFF830A60u, ROTATE_ANIMS = 0xFF830C40u, ZIP = 0xFF831820u;
constexpr uint32_t ANIMODE2 = 0x6E0, ATTACK_TYPE = 0x5E0, OBJ_CONTROL = 0x780, CAN_MOVE_DIR = 0x470,
                   WALK_FAST = 0xB40, CONSECUTIVE_HITS = 0xE50, ANI_SPEED = 0x650,
                   M_FLIPH = 0x10, MODE_ONGROUND = 4, MULT = 0xE6,
                   GRND_MULT = 0x180;
constexpr int MODE_INTURN_BIT = 1, MODE_UNINT_BIT = 2;
uint32_t pcnt;

// The walk handlers (walk_table targets): flip 0 none / 1 clear M_FLIPH (right) / 2 set it (left); `alt`: down
// blocked (CAN_MOVE_DIR) -> that handler.
struct WalkH {
    uint32_t addr;
    int flip;
    uint32_t alt, dir;
};
const WalkH handlers[] = {
    {0xFF8318F0u, 0, 0, 1},           {0xFF831C80u, 0, 0, 2},           {0xFF831E30u, 2, 0, 4},
    {0xFF831F20u, 2, 0, 5},           {0xFF831D00u, 2, 0xFF831E30u, 6}, {0xFF831A60u, 1, 0, 8},
    {0xFF831970u, 1, 0, 9},           {0xFF831B50u, 1, 0xFF831A60u, 10},
};

Probe p_w("execute_walk"), p_w_sound("execute_walk: step sound (WALK_SOUND original)"),
    p_w_turn("execute_walk: turning"), p_w_turn_rest("execute_walk: turning, stick at rest: stop"),
    p_w_stand("execute_walk: stick at rest: stand"), p_w_step("execute_walk: a walk handler"),
    p_w_blocked("execute_walk: down blocked: sideways"), p_w_other("execute_walk: other table entry (original)");
Probe p_sv_slow("set_velocities: walking backwards"), p_sv_gnd("set_velocities: opponent down / walking fast"),
    p_sv_slow_z("set_velocities: backing up or down");
Probe p_cw_risk("change_walk_anim: risk cleared"), p_cw_fast("change_walk_anim: fast legs"),
    p_cw_unint("change_walk_anim: uninterruptible torso");
}  // namespace walk

// a0 = facing (bits) -> a0 = facing 0-7 (convert_table)

// a0 = the rotate (stand) animation by FACING_DIR and NEW_FACING_DIR; FACING_DIR = NEW_FACING_DIR.



namespace {

// A walk handler of execute_walk's table (entered by `call a0`: its RETS returns to WALK_RETS).

}  // namespace

// From NO_SOUND_CALL on (also the native continuation after WALK_SOUND).


// ---- WRESTLE2.ASM ck_teammate_pin, raisearm_check, can_pin ---------------------------------------------------------
namespace pin {
constexpr uint32_t CK_TEAMMATE_PIN = 0xFF83F010u, RAISEARM_CHECK = 0xFF841460u, CAN_PIN = 0xFF842450u;
constexpr uint32_t CLOSEST_DIST = 0x360, CLOSEST_ZDIST = 0x390, WHOPINNEDME = 0x520, PTIME = 0x30, M_PINNED = 0x20, M_KOD = 0x80;
constexpr int B_DID_PIN = 1, B_PINABLE = 9;
uint32_t final_ptr;
Probe p_tp_yes("ck_teammate_pin: a teammate has pinned"), p_tp_no("ck_teammate_pin: none");
Probe p_ra_rumble("raisearm_check: rumble, the player, final not over"), p_ra_alive("raisearm_check: an opponent alive");
Probe p_ra_zombie("raisearm_check: an opponent is a zombie"), p_ra_out("raisearm_check: I am outside: raise");
Probe p_ra_in("raisearm_check: an opponent is inside"), p_ra_yes("raisearm_check: all down outside: raise");
Probe p_cp_alive("can_pin: an opponent alive"), p_cp_far("can_pin: too far"), p_cp_notpinable("can_pin: not pinable");
Probe p_cp_yes("can_pin: pin him");
}  // namespace pin

// C=1 if a teammate (same side, not me) has pinned (B_DID_PIN). a2, a3 kept.

// C=1 (raise the arm) if every opponent is dead (no zombie) and either I am outside or all of them are; not in the
// rumble for a player before the final is over.

// C=1 (pin) if every opponent is dead (no zombie), the closest is near and pinable: pin him.

// ---- WRESTLE.ASM: small routines of the wrestler process loop -----------------------------------------------------
namespace wl {
constexpr uint32_t SET_WRESTLER_XFLIP = 0xFF829730u;
constexpr uint32_t OBJ_CONTROL_W = 0x780, M_FLIPH_W = 0x10;
Probe p_xf_left("set_wrestler_xflip: facing left (flipped)"), p_xf_right("set_wrestler_xflip: facing right");
Probe p_ul_cut("update_links: attached one holds another: cut");
}  // namespace wl

// a0 = wrestler: the image flipped unless he faces right.

// ---- WRESTLE2.ASM is_a14_behind / WRESTLE.ASM calc_closest(2): the closest opponent ---------------------------
namespace cc {
constexpr uint32_t IS_A14_BEHIND = 0xFF845340u;
// Fields (as offsets: several names are taken in this file).
constexpr uint32_t F_XPOSINT = 0x110, F_FACING = 0x4C0;
Probe p_behind("is_a14_behind: behind"), p_ahead("is_a14_behind: ahead");
}  // namespace cc

// a14 = a wrestler: C set when a13 has him behind (faces away from him).

bool rope_command(gsp_t *c, Blocks &blk);  // ROPES.ASM (ropes.cpp)


// ---- UTIL.ASM RNDRNG0 ----------------------------------------------------------------------------------------------
// a0 = range -> a0 = a random number 0..a0 (high half of RAND * (a0+1)). RAND is stirred with itself, the video
// beam position (HCOUNT: read at the same point of the time slice as the original, so the same value) and SP.

bool register_wrestle(const SymbolLookup &sym, std::string &error)
{
    vln_right_rope = need(sym, "vln_right_rope", error);
    vln_left_rope = need(sym, "vln_left_rope", error);
    roll_table = need(sym, "__blk256#roll_table", error);
    mode_table = need(sym, "__blk185#mode_table", error);
    sqroot_tab = need(sym, "__blk1#sqroot_tab", error);
    process_ptrs = need(sym, "process_ptrs", error);
    punch_dtime1 = need(sym, "punch_dtime1", error);
    but_offs = need(sym, "but_offs", error);
    but_offs2 = need(sym, "but_offs2", error);
    joy_offs = need(sym, "joy_offs", error);
    switches_cur = need(sym, "switches_cur", error);
    switches_down = need(sym, "switches_down", error);
    switches_up = need(sym, "switches_up", error);
    vln_right_matedge = need(sym, "vln_right_matedge", error);
    vln_left_matedge = need(sym, "vln_left_matedge", error);
    halt = need(sym, "HALT", error);
    gamstate = need(sym, "GAMSTATE", error);
    xflip_table = need(sym, "__blk335#xflip_table", error);
    pstatus = need(sym, "PSTATUS", error);
    worldtlx = need(sym, "WORLDTLX", error);
    allow_offscrn = need(sym, "allow_offscrn", error);
    ditch_getup_meter_a9 = need(sym, "ditch_getup_meter_a9", error);
    in_finish_move = need(sym, "in_finish_move", error);
    royal_rumble = need(sym, "royal_rumble", error);
    num_opps = need(sym, "NUM_OPPS", error);
    wrestler_x = need(sym, "wrestler_x", error);
    wrestler_y = need(sym, "wrestler_y", error);
    wrestler_z = need(sym, "wrestler_z", error);
    worldtly = need(sym, "WORLDTLY", error);
    wrest_joystat = need(sym, "wrest_joystat", error);
    round_tickcount = need(sym, "round_tickcount", error);
    face_turnbuckle = need(sym, "__blk185#face_turnbuckle", error);
    climb_anims = need(sym, "__blk185#climb_anims", error);
    set_rotate_anim_addr = need(sym, "set_rotate_anim", error);
    bounce_xoffsets = need(sym, "__blk586#bounce_xoffsets", error);
    bounce_anims = need(sym, "__blk586#bounce_anims", error);
    rand_seed = need(sym, "RAND", error);
    walk::pcnt = need(sym, "PCNT", error);
    pin::final_ptr = need(sym, "FINAL_PTR", error);
    if (error.empty() && (need(sym, "WALK_SOUND", error) != walk::WALK_SOUND ||
                          need(sym, "__blk591#walk_table", error) != walk::WALK_TABLE))
        error = "execute_walk: WALK_SOUND / walk_table moved";
    if (need(sym, "mv_tbl", error) != CK_MV_TBL && error.empty()) error = "ck_ignore: mv_tbl moved";
    if (!error.empty()) return false;
    const bool ok = register_leaves(sym, error, {
        {"scroll_world", SCROLL_WORLD, leaf_entry<scroll_world>},
        {"check_secret_moves", CHECK_SECRET_MOVES, leaf_entry<check_secret_moves>},
    });
    if (!ok) return false;
    {
        const std::pair<uint32_t, gsp_native_fn> loop_entries[] = {
        {0xFF83DBA0u, leaf_entry<read_switches_entry<0xFF83DBA0u>>},
        {0xFF83E530u, leaf_entry<read_switches_entry<0xFF83E530u>>},
        {0xFF83E730u, leaf_entry<read_switches_entry<0xFF83E730u>>},
        };
        for (const auto &[addr, fn] : loop_entries)
            if (!gsp_native_register(addr, 1, fn, "read_switches (a call's return)")) {
                error = "cannot register native read_switches returns";
                return false;
            }
    }
    {
        const gsp_native_fn held_fns[] = {leaf_entry<secret_held_after<0>>, leaf_entry<secret_held_after<1>>,
                                          leaf_entry<secret_held_after<2>>, leaf_entry<secret_held_after<3>>,
                                          leaf_entry<secret_held_after<4>>, leaf_entry<secret_held_after<5>>,
                                          leaf_entry<secret_held_after<6>>, leaf_entry<secret_held_after<7>>};
        for (int i = 0; i < 8; i++) {
            secret_held[i].dtime_addr = need(sym, secret_held[i].dtime, error);
            if (!error.empty()) return false;
            if (!gsp_native_register(secret_held[i].rest + 0x50, 1, held_fns[i],
                                     "check_secret_moves@after get_<button>_dtime")) {
                error = "cannot register native secret move hold checks";
                return false;
            }
        }
    }
    if (!gsp_native_register(SECRET_COND_RET, 1, after_secret_condition, "check_secret_moves@after condition")) {
        error = "cannot register native continuations of WRESTLE";
        return false;
    }
    return true;
}


// Rewritten in C++ (src/game/leaves.cpp): adapters for the old native callers (call_leaf).
namespace {
template <void (*F)(gsp_t *)>
bool cpp_leaf(gsp_t *c)
{
    F(c);
    if (c->stop) return false;
    leaf_rets(c);
    return true;
}
}  // namespace
bool get_opp_plyrmode(gsp_t *c, Blocks &) { return cpp_leaf<game::get_opp_plyrmode>(c); }
bool get_opp_process(gsp_t *c, Blocks &) { return cpp_leaf<game::get_opp_process>(c); }
bool get_process_ptr(gsp_t *c, Blocks &) { return cpp_leaf<game::get_process_ptr>(c); }
bool get_punch_dtime(gsp_t *c, Blocks &) { return cpp_leaf<game::get_punch_dtime>(c); }
bool get_but_val_cur(gsp_t *c, Blocks &) { return cpp_leaf<game::get_but_val_cur>(c); }
bool get_but_val_down(gsp_t *c, Blocks &) { return cpp_leaf<game::get_but_val_down>(c); }
bool get_stick_val_cur(gsp_t *c, Blocks &) { return cpp_leaf<game::get_stick_val_cur>(c); }
bool get_stick_val_down(gsp_t *c, Blocks &) { return cpp_leaf<game::get_stick_val_down>(c); }
bool get_stick_val_up(gsp_t *c, Blocks &) { return cpp_leaf<game::get_stick_val_up>(c); }
bool wres_get_but_val_down(gsp_t *c, Blocks &) { return cpp_leaf<game::wres_get_but_val_down>(c); }
bool wres_get_stick_val_down(gsp_t *c, Blocks &) { return cpp_leaf<game::wres_get_stick_val_down>(c); }
bool wres_get_stick_val_up(gsp_t *c, Blocks &) { return cpp_leaf<game::wres_get_stick_val_up>(c); }
bool calc_line_x(gsp_t *c, Blocks &) { return cpp_leaf<game::calc_line_x>(c); }
bool get_rope_x(gsp_t *c, Blocks &) { return cpp_leaf<game::get_rope_x>(c); }
bool calc_ground_y(gsp_t *c, Blocks &) { return cpp_leaf<game::calc_ground_y>(c); }
bool set_wrestler_xflip(gsp_t *c, Blocks &) { return cpp_leaf<game::set_wrestler_xflip>(c); }
bool is_a14_behind(gsp_t *c, Blocks &) { return cpp_leaf<game::is_a14_behind>(c); }
bool ck_ignore(gsp_t *c, Blocks &) { return cpp_leaf<game::ck_ignore>(c); }

namespace {
template <bool (*F)(gsp_t *)>
bool cpp_leaf_b(gsp_t *c)
{
    if (!F(c) || c->stop) return false;
    leaf_rets(c);
    return true;
}
}  // namespace
bool convert_facing(gsp_t *c, Blocks &) { return cpp_leaf<game::convert_facing>(c); }
bool set_rotate_anim(gsp_t *c, Blocks &) { return cpp_leaf<game::set_rotate_anim>(c); }
bool set_velocities(gsp_t *c, Blocks &) { return cpp_leaf<game::set_velocities>(c); }
bool change_walk_anim(gsp_t *c, Blocks &) { return cpp_leaf_b<game::change_walk_anim>(c); }
bool execute_walk(gsp_t *c, Blocks &) { return cpp_leaf_b<game::execute_walk>(c); }
bool bounce_off_ropes(gsp_t *c, Blocks &) { return cpp_leaf_b<game::bounce_off_ropes>(c); }

bool keep_attached(gsp_t *c, Blocks &) { return cpp_leaf<game::keep_attached>(c); }
bool master_keep_attached(gsp_t *c, Blocks &) { return cpp_leaf<game::master_keep_attached>(c); }

bool ck_teammate_pin(gsp_t *c, Blocks &) { return cpp_leaf<game::ck_teammate_pin>(c); }
bool raisearm_check(gsp_t *c, Blocks &) { return cpp_leaf<game::raisearm_check>(c); }
bool can_pin(gsp_t *c, Blocks &) { return cpp_leaf<game::can_pin>(c); }

bool get_mpart_offsets(gsp_t *c, Blocks &) { return cpp_leaf<game::get_mpart_offsets>(c); }
bool get_mpart_xsize(gsp_t *c, Blocks &) { return cpp_leaf<game::get_mpart_xsize>(c); }
bool do_roll(gsp_t *c, Blocks &) { return cpp_leaf<game::do_roll>(c); }
bool tgt_ground(gsp_t *c, Blocks &) { return cpp_leaf<game::tgt_ground>(c); }
bool set_target_offsets(gsp_t *c, Blocks &) { return cpp_leaf<game::set_target_offsets>(c); }
bool square_root(gsp_t *c, Blocks &) { return cpp_leaf<game::square_root>(c); }
bool rndrng0(gsp_t *c, Blocks &) { return cpp_leaf<game::rndrng0>(c); }
bool change_image(gsp_t *c, Blocks &) { return cpp_leaf_b<game::change_image>(c); }

bool climb_turnbuckle(gsp_t *c, Blocks &) { return cpp_leaf_b<game::climb_turnbuckle>(c); }

}  // namespace wwf::native

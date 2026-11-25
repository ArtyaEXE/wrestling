// SPECIAL.ASM: the particle processes (sweat globs, debris) and their helpers:
//  - sp_velocity_add (position += velocity, y velocity -= gravity), sp_standard_bounce (half the speed back up off
//    the ground), sp_update_pos / sp_update_pos_single (the object - and its shadow - from the particle's position:
//    z below the mat outside the ring, y scaled by z, the shadow's x jiggled by PCNT; the 6 low control bits);
//  - sp_animate (a frame: image, palette only if it changed - pal_getf in the original, with a native continuation;
//    a command: the original's #command), sp_change_anim;
//  - glob_loop (a glob falls; on the ground it splashes) and react_debris2's #lp (debris: hit-ground code, lifespan).
// The rare ends (a particle dies: DELOBJ, SUCIDE) go on in the original.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t SP_VELOCITY_ADD = 0xFF862820u, SP_STANDARD_BOUNCE = 0xFF8629D0u, SP_UPDATE_POS = 0xFF862AD0u,
                   SP_UPDATE_POS_SINGLE = 0xFF862F80u, SP_CHANGE_ANIM = 0xFF863230u, SP_ANIMATE = 0xFF8632F0u,
                   SPA_R_PAL = 0xFF8634E0u, SPA_COMMAND = 0xFF863620u, PAL_GETF = 0xFF815100u,
                   PRCSLP_A = 0xFF818480u;
constexpr uint32_t GLOB = 0xFF879890u, GLOB_WAKE = 0xFF8798D0u, GLOB_R_ANIM = 0xFF879930u, GLOB_R_CHANGE = 0xFF879B60u,
                   GLOB_DIE = 0xFF879B90u, SPLASH_A = 0xFF87C930u, SPLASH_B = 0xFF87CA60u;
constexpr uint32_t DEB_LP = 0xFF86D5D0u, DEB_R_HITGND = 0xFF86D620u, DEB_WAKE = 0xFF86D690u,
                   DEB_R_ANIM = 0xFF86D6B0u, DEB_DIE = 0xFF86D740u;
constexpr uint32_t PCNT_A = 0x010F22A0u, ROLLING_COUNT = 0x0105C440u, Y_SCALE_MULTIPLIER = 0x3566;
constexpr uint32_t SP_OBJ_XPOS = 0x100, SP_OBJ_YPOS = 0x120, SP_OBJ_YPOSINT = 0x130, SP_OBJ_ZPOS = 0x140,
                   SP_OBJ_ZPOSINT = 0x150, SP_OBJCONTROL = 0x180, SP_ANIBASE = 0x190, SP_ANIPC = 0x1B0,
                   SP_ANICNT = 0x1D0, SP_LIFESPAN = 0x1E0, SP_DIE = 0x1F0, SP_OBJ = 0x230, SP_SHADOW_OBJ = 0x250,
                   SP_INRING = 0x350, SP_GROUND_Y = 0x360, SP_GRAVITY = 0x380, SP_OBJ_XVEL = 0x3A0,
                   SP_OBJ_YVEL = 0x3C0, SP_OBJ_ZVEL = 0x3E0, SP_HITGND_CODE = 0x420;
constexpr uint32_t OXVAL = 0x80, OXPOS = 0x90, OYVAL = 0xA0, OYPOS = 0xB0, OZVAL = 0xC0, OCTRL = 0xF0, OSAG = 0x110,
                   OSIZE = 0x130, OPAL = 0x150, OIMG = 0x170, ODXOFF = 0x220, ODYOFF = 0x230, ICMAP = 0x70,
                   ISAG = 0x40, IANIOFFX = 0x20, IANIOFFY = 0x30, ICTRL = 0x60;

Probe p_bounce("sp_standard_bounce: off the ground"), p_upd_out("sp_update_pos: outside, below the mat"),
    p_ups_out("sp_update_pos_single: outside, below the mat"), p_an_dead("sp_animate: dying"),
    p_an_frame("sp_animate: a frame"), p_an_pal("sp_animate: a new palette (the original)"),
    p_an_cmd("sp_animate: a command (the original)"), p_glob("glob_loop: a tick"),
    p_glob_gnd("glob_loop: on the ground: splash"), p_glob_die("glob_loop: dies (the original)"),
    p_deb("react_debris2: a tick"), p_deb_other("react_debris2: hit-ground code not the standard bounce"),
    p_deb_die("react_debris2: dies (the original)"), p_an_wait("sp_animate: waits (y velocity / ground)"), p_an_landed("sp_animate: hit the ground");

bool sp_velocity_add(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SP_VELOCITY_ADD, 16);
    c->r[A1] = mov_ld(c, c->r[A13] + SP_OBJ_XPOS, 1);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_XVEL, 1);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    gsp_st(c, c->r[A13] + SP_OBJ_XPOS, 1, c->r[A1]);
    c->r[A1] = mov_ld(c, c->r[A13] + SP_OBJ_YPOS, 1);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YVEL, 1);
    c->r[A14] = mov_ld(c, c->r[A13] + SP_GRAVITY, 1);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A14], 0);
    gsp_st(c, c->r[A13] + SP_OBJ_YVEL, 1, c->r[A0]);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    gsp_st(c, c->r[A13] + SP_OBJ_YPOS, 1, c->r[A1]);
    c->r[A1] = mov_ld(c, c->r[A13] + SP_OBJ_ZPOS, 1);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_ZVEL, 1);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    gsp_st(c, c->r[A13] + SP_OBJ_ZPOS, 1, c->r[A1]);
    leaf_rets(c);
    return true;
}

bool sp_standard_bounce(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SP_STANDARD_BOUNCE, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YVEL, 1);
    if (!is_p(c)) {
        LEAF_BLK(0xFF862A00u, 4);
        c->r[A1] = mov_ld(c, c->r[A13] + SP_OBJ_YPOS, 1);
        c->r[A14] = mov_ld(c, c->r[A13] + SP_GROUND_Y, 1);
        gsp_sub(c, c->r[A14], c->r[A1], 0);
        if (!is_le(c)) {
            hit(p_bounce);
            LEAF_BLK(0xFF862A60u, 4);
            gsp_st(c, c->r[A13] + SP_OBJ_YPOS, 1, c->r[A14]);
            c->r[A0] = gsp_sra(c, c->r[A0], 1);
            c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);                  // neg
            gsp_st(c, c->r[A13] + SP_OBJ_YVEL, 1, c->r[A0]);
        }
    }
    LEAF_BLK(0xFF862AC0u, 1);                                       // #ok
    leaf_rets(c);
    return true;
}

bool sp_update_pos(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SP_UPDATE_POS, 6);
    c->r[A8] = mov_ld(c, c->r[A13] + SP_OBJ, 1);
    c->r[A9] = mov_ld(c, c->r[A13] + SP_SHADOW_OBJ, 1);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_ZPOS, 1);
    c->r[A0] |= 0x10000000u;
    c->z = c->r[A0] == 0;
    c->r[A14] = mov_ld(c, c->r[A13] + SP_INRING, 0);
    if (!c->z) {
        LEAF_BLK(0xFF862B90u, 2);
        gsp_sub(c, c->r[A0], 0x15AC0000u, 0);
        if (!is_gt(c)) {
            hit(p_upd_out);
            LEAF_BLK(0xFF862BD0u, 1);
            c->r[A0] = gsp_sub(c, c->r[A0], 0x01E50000u, 0);
        }
    }
    LEAF_BLK(0xFF862C00u, 29);                                      // #inring
    gsp_st(c, c->r[A8] + OZVAL, 1, c->r[A0]);
    gsp_st(c, c->r[A9] + OZVAL, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OXVAL, 1, gsp_ld(c, c->r[A13] + SP_OBJ_XPOS, 1));
    gsp_st(c, c->r[A9] + OXVAL, 1, gsp_ld(c, c->r[A13] + SP_OBJ_XPOS, 1));
    c->r[A0] = mov(c, Y_SCALE_MULTIPLIER);
    c->r[A1] = mov_ld(c, c->r[A13] + SP_OBJ_ZPOSINT, 0);
    gsp_mpyu(c, A0, A1);
    c->r[A2] = mov(c, c->r[A1]);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YPOS, 1);
    c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
    gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A1]);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_GROUND_Y, 1);
    c->r[A2] = gsp_sub(c, c->r[A2], c->r[A0], 0);
    gsp_st(c, c->r[A9] + OYVAL, 1, c->r[A2]);
    c->r[A0] = mov_ld(c, c->r[A9] + OXPOS, 0);                      // shake the shadow
    c->r[A0] &= ~1u;
    c->z = c->r[A0] == 0;
    c->r[A1] = mov_ld(c, PCNT_A, 0);
    c->r[A1] &= 1;
    c->z = c->r[A1] == 0;
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    c->r[A1] = mov_ld(c, c->r[A9] + OYPOS, 0);
    c->r[A1] &= 1;
    c->z = c->r[A1] == 0;
    c->r[A0] ^= c->r[A1];
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A9] + OXPOS, 0, c->r[A0]);
    c->r[A7] = mov_ld(c, c->r[A13] + SP_OBJCONTROL, 0);
    c->r[A7] &= 0x3F;
    c->z = c->r[A7] == 0;
    c->fs[0] = 6;                                                   // setf 6,0,0
    c->fe[0] = 0;
    gsp_st(c, c->r[A8] + OCTRL, 0, c->r[A7]);
    c->fs[0] = 16;                                                  // setf 16,1,0
    c->fe[0] = 1;
    leaf_rets(c);
    return true;
}

bool sp_update_pos_single(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SP_UPDATE_POS_SINGLE, 5);
    c->r[A8] = mov_ld(c, c->r[A13] + SP_OBJ, 1);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_ZPOS, 1);
    c->r[A0] |= 0x10000000u;
    c->z = c->r[A0] == 0;
    c->r[A14] = mov_ld(c, c->r[A13] + SP_INRING, 0);
    if (!c->z) {
        LEAF_BLK(0xFF863020u, 2);
        gsp_sub(c, c->r[A0], 0x15AC0000u, 0);
        if (!is_gt(c)) {
            hit(p_ups_out);
            LEAF_BLK(0xFF863060u, 1);
            c->r[A0] = gsp_sub(c, c->r[A0], 0x01E50000u, 0);
        }
    }
    LEAF_BLK(0xFF863090u, 15);                                      // #inring2
    gsp_st(c, c->r[A8] + OZVAL, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OXVAL, 1, gsp_ld(c, c->r[A13] + SP_OBJ_XPOS, 1));
    c->r[A0] = mov(c, Y_SCALE_MULTIPLIER);
    c->r[A1] = mov_ld(c, c->r[A13] + SP_OBJ_ZPOSINT, 0);
    gsp_mpyu(c, A0, A1);
    c->r[A2] = mov(c, c->r[A1]);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YPOS, 1);
    c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
    gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A1]);
    c->r[A7] = mov_ld(c, c->r[A13] + SP_OBJCONTROL, 0);
    c->r[A7] &= 0x3F;
    c->z = c->r[A7] == 0;
    c->fs[0] = 6;
    c->fe[0] = 0;
    gsp_st(c, c->r[A8] + OCTRL, 0, c->r[A7]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    leaf_rets(c);
    return true;
}

// sp_animate from its entry or the return of pal_getf. a8 = the object.
bool sp_animate_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == SPA_R_PAL) goto r_pal;
    LEAF_BLK(SP_ANIMATE, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_DIE, 0);
    if (!c->z) {
        hit(p_an_dead);
        goto exit;
    }
    LEAF_BLK(0xFF863320u, 4);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_ANICNT, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
    gsp_st(c, c->r[A13] + SP_ANICNT, 0, c->r[A0]);
    if (is_gt(c)) goto exit;
next_command:
    LEAF_BLK(0xFF863380u, 3);                                       // next_command
    c->r[A4] = mov_ld(c, c->r[A13] + SP_ANIPC, 1);
    c->r[A0] = mov_ld(c, c->r[A4], 0);
    c->r[A4] += c->fs[0];
    if (c->n) {                                                     // #command: through #ani_commands
        LEAF_BLK(SPA_COMMAND, 5);
        c->r[A0] &= 0xFF;
        c->z = c->r[A0] == 0;
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], 0xFF8636B0u, 0);            // #ani_commands
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        switch (c->r[A0]) {                                         // jump a0
        case 0xFF863890u:                                           // _asp_zip
        case 0xFF8638C0u:                                           // _asp_end
            LEAF_BLK(c->r[A0], 2);
            gsp_st(c, c->r[A13] + SP_ANIPC, 1, c->r[A4]);
            goto next_command;
        case 0xFF8638F0u:                                           // _asp_die
            LEAF_BLK(0xFF8638F0u, 3);
            c->r[A0] = 2;                                           // movk
            gsp_st(c, c->r[A13] + SP_DIE, 0, c->r[A0]);
            leaf_rets(c);
            return true;
        case 0xFF863930u:                                           // _asp_repeat
            LEAF_BLK(0xFF863930u, 2);
            gsp_st(c, c->r[A13] + SP_ANIPC, 1, gsp_ld(c, c->r[A13] + SP_ANIBASE, 1));
            goto next_command;
        case 0xFF863970u:                                           // _asp_goto
            LEAF_BLK(0xFF863970u, 2);
            gsp_st(c, c->r[A13] + SP_ANIPC, 1, gsp_ld(c, c->r[A4], 1));
            goto next_command;
        case 0xFF863E80u:                                           // _asp_waitnegyvel
            hit(p_an_wait);
            LEAF_BLK(0xFF863E80u, 2);
            c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YVEL, 1);
            if (is_p(c)) goto wait;                                 // still going up: this command again
            LEAF_BLK(0xFF863EB0u, 4);
            c->r[A0] = 0;                                           // clr
            c->z = 1;
            gsp_st(c, c->r[A13] + SP_OBJ_YVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_ANIPC, 1, c->r[A4]);
            goto next_command;
        case 0xFF863F60u:                                           // _asp_zeroyvel
            LEAF_BLK(0xFF863F60u, 4);
            c->r[A0] = 0;
            c->z = 1;
            gsp_st(c, c->r[A13] + SP_OBJ_YVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_ANIPC, 1, c->r[A4]);
            goto next_command;
        case 0xFF863FD0u:                                           // _asp_waithitgnd
            hit(p_an_wait);
            LEAF_BLK(0xFF863FD0u, 2);
            c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YVEL, 1);
            if (is_p(c)) goto no_gnd;
            LEAF_BLK(0xFF864000u, 4);
            c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YPOSINT, 0);
            c->r[A1] = mov_ld(c, c->r[A13] + SP_GROUND_Y + 0x10, 0);
            gsp_sub(c, c->r[A0], c->r[A1], 0);
            if (is_gt(c)) goto no_gnd;
            hit(p_an_landed);
            LEAF_BLK(0xFF864060u, 4);
            c->r[A1] = gsp_sll(c, c->r[A1], 16);
            gsp_st(c, c->r[A13] + SP_OBJ_YPOS, 1, c->r[A1]);
            gsp_st(c, c->r[A13] + SP_ANIPC, 1, c->r[A4]);
            goto next_command;
        no_gnd:
            LEAF_BLK(0xFF8640D0u, 3);                               // __blk599#no_gnd
            c->r[A0] = 1;                                           // movk
            gsp_st(c, c->r[A13] + SP_ANICNT, 0, c->r[A0]);
            leaf_rets(c);
            return true;
        wait:
            LEAF_BLK(0xFF863F20u, 3);                               // __blk597#wait
            c->r[A0] = 1;
            gsp_st(c, c->r[A13] + SP_ANICNT, 0, c->r[A0]);
            leaf_rets(c);
            return true;
        default:
            hit(p_an_cmd);
            c->pc = c->r[A0];                                       // the original's command
            return false;
        }
    }
    hit(p_an_frame);
    LEAF_BLK(0xFF8633C0u, 8);
    gsp_st(c, c->r[A13] + SP_ANICNT, 0, c->r[A0]);
    c->r[A2] = mov_ld(c, c->r[A4], 1);
    c->r[A4] += c->fs[1];
    c->r[A1] = mov_ld(c, c->r[A8] + OIMG, 1);
    c->r[A1] = mov_ld(c, c->r[A1] + ICMAP, 1);
    gsp_st(c, c->r[A8] + OIMG, 1, c->r[A2]);
    c->r[A0] = mov_ld(c, c->r[A2] + ICMAP, 1);
    gsp_sub(c, c->r[A1], c->r[A0], 0);
    if (!c->z) {
        hit(p_an_pal);
        LEAF_BLK(0xFF863490u, 2);
        c->r[A0] = mov_ld(c, c->r[A2] + ICMAP, 1);
        call_original(c, PAL_GETF, SPA_R_PAL);                      // calla pal_getf
        return false;
    r_pal:
        LEAF_BLK(SPA_R_PAL, 1);
        gsp_st(c, c->r[A8] + OPAL, 1, c->r[A0]);
    }
    LEAF_BLK(0xFF863500u, 6);                                       // #no_change
    gsp_st(c, c->r[A8] + OSIZE, 1, gsp_ld(c, c->r[A2], 1));
    gsp_st(c, c->r[A8] + OSAG, 1, gsp_ld(c, c->r[A2] + ISAG, 1));
    gsp_st(c, c->r[A8] + ODXOFF, 0, gsp_ld(c, c->r[A2] + IANIOFFX, 0));
    gsp_st(c, c->r[A8] + ODYOFF, 0, gsp_ld(c, c->r[A2] + IANIOFFY, 0));
    gsp_wr(c, c->r[A8] + OCTRL + 7, 8, gsp_sext(gsp_rd(c, c->r[A2] + ICTRL + 7, 8), 8));
    gsp_st(c, c->r[A13] + SP_ANIPC, 1, c->r[A4]);
exit:
    LEAF_BLK(0xFF863610u, 1);                                       // _exit
    leaf_rets(c);
    return true;
}
bool sp_animate(gsp_t *c, Blocks &blk)
{
    return sp_animate_at(c, blk, SP_ANIMATE);
}

// a0 = the animation.
bool sp_change_anim(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SP_CHANGE_ANIM, 6);
    gsp_st(c, c->r[A13] + SP_ANIBASE, 1, c->r[A0]);
    gsp_st(c, c->r[A13] + SP_ANIPC, 1, c->r[A0]);
    c->r[A0] = 1;                                                   // movk
    gsp_st(c, c->r[A13] + SP_ANICNT, 0, c->r[A0]);
    c->r[A8] = mov_ld(c, c->r[A13] + SP_OBJ, 1);
    if (!call_leaf(c, 0xFF8632E0u, sp_animate)) return false;
    LEAF_BLK(0xFF8632E0u, 1);
    leaf_rets(c);
    return true;
}

// The ends of the particle processes: DELOBJ the object (and its shadow), (debris: one less), SUCIDE.
constexpr uint32_t DELOBJ_A = 0xFF803660u, SUCIDE_END = 0xFF8185E0u, DEBRIS_COUNT = 0x0110B300u,
                   SP_OBJ_L = 0x230;
constexpr uint32_t GLOB_DIE2 = 0xFF879BE0u, DEB_DIE2 = 0xFF86D790u, DEB_DIE3 = 0xFF86D7E0u, SW_DIE_A = 0xFF877440u,
                   SW_DIE2 = 0xFF877490u;
Probe p_sp_end("particle: the end (DELOBJ, SUCIDE)");
// `at`: move *a13(off),a0,L / calla DELOBJ (returns to `ret`).
bool sp_delobj(gsp_t *c, Blocks &blk, uint32_t at, uint32_t off, uint32_t ret)
{
    hit(p_sp_end);
    LEAF_BLK(at, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + off, 1);
    call_original(c, DELOBJ_A, ret);
    return false;
}
// `at`: jauc SUCIDE.
bool sp_sucide(gsp_t *c, Blocks &blk, uint32_t at)
{
    LEAF_BLK(at, 1);
    c->pc = SUCIDE_END;
    return false;
}
template <uint32_t A>
bool sp_end_entry(gsp_t *c, Blocks &blk)
{
    switch (A) {
    case GLOB_DIE: return sp_delobj(c, blk, A, SP_OBJ_L, GLOB_DIE2);
    case DEB_DIE: return sp_delobj(c, blk, A, SP_OBJ_L, DEB_DIE2);
    case DEB_DIE2: return sp_delobj(c, blk, A, SP_SHADOW_OBJ, DEB_DIE3);
    case SW_DIE_A: return sp_delobj(c, blk, A, SP_OBJ_L, SW_DIE2);
    case DEB_DIE3: {
        LEAF_BLK(A, 4);
        c->r[A14] = mov_ld(c, DEBRIS_COUNT, 0);
        c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
        gsp_st(c, DEBRIS_COUNT, 0, c->r[A14]);
        c->pc = SUCIDE_END;
        return false;
    }
    default: return sp_sucide(c, blk, A);
    }
}

// DO_EYES's #lp4 (SPECIAL __blk1192): SLEEPK 1, velocity, position, animation; a bounce off the ground (y speed
// reversed, a quarter lost); SP_LIFESPAN ticks, then DELOBJ and SUCIDE.
namespace eyes {
constexpr uint32_t LP4 = 0xFF87D450u, WAKE = 0xFF87D490u, R_VEL = 0xFF87D4B0u, R_POS = 0xFF87D4D0u,
                   R_ANIM = 0xFF87D4F0u, BOUNCE = 0xFF87D550u, NO_GND2 = 0xFF87D5F0u, END = 0xFF87D650u,
                   END2 = 0xFF87D6A0u;
}
Probe p_eyes("DO_EYES #lp4: a tick");
bool eyes_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace eyes;
    switch (at) {
    case LP4: break;
    case WAKE: goto wake;
    case R_VEL: goto r_vel;
    case R_POS: goto r_pos;
    case R_ANIM: goto r_anim;
    case BOUNCE: goto bounce;
    case NO_GND2: goto no_gnd2;
    case END: return sp_delobj(c, blk, END, 0x230, END2);
    case END2: return sp_sucide(c, blk, END2);
    default: return false;
    }
    for (;;) {
        LEAF_BLK(LP4, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        hit(p_eyes);
        LEAF_BLK(WAKE, 1);
        if (!call_leaf(c, R_VEL, sp_velocity_add)) return false;
    r_vel:
        LEAF_BLK(R_VEL, 1);
        if (!call_leaf(c, R_POS, sp_update_pos_single)) return false;
    r_pos:
        LEAF_BLK(R_POS, 1);
        if (!call_leaf(c, R_ANIM, sp_animate)) return false;
    r_anim:
        LEAF_BLK(R_ANIM, 4);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x130, 0);                 // SP_OBJ_YPOSINT
        c->r[A1] = mov_ld(c, c->r[A13] + 0x370, 0);                 // SP_GROUND_Y+10h
        gsp_sub(c, c->r[A0], c->r[A1], 0);
        if (!is_gt(c)) {
        bounce:
            LEAF_BLK(BOUNCE, 7);
            gsp_st(c, c->r[A13] + 0x130, 0, c->r[A1]);
            c->r[A1] = mov_ld(c, c->r[A13] + 0x3C0, 1);             // SP_OBJ_YVEL
            c->r[A0] = mov(c, c->r[A1]);
            c->r[A1] = gsp_sra(c, c->r[A1], 2);
            c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
            c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);
            gsp_st(c, c->r[A13] + 0x3C0, 1, c->r[A0]);
        }
    no_gnd2:
        LEAF_BLK(NO_GND2, 4);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x1E0, 0);                 // SP_LIFESPAN
        c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
        gsp_st(c, c->r[A13] + 0x1E0, 0, c->r[A0]);
        if (c->z) break;
    }
    return sp_delobj(c, blk, END, 0x230, END2);
}
template <uint32_t A>
bool eyes_entry(gsp_t *c, Blocks &blk) { return eyes_at(c, blk, A); }

// The starts of CREATE_SWEAT and react_debris: a random chance (RNDPER, the original's native entry) that usually
// says no (then SUCIDE). Yes: the rest is the original's.
namespace starts {
constexpr uint32_t RNDPER_A = 0xFF80FE30u, SWEAT = 0xFF876960u, SW_RND = 0xFF8769D0u, SW_R = 0xFF876A20u,
                   SW_NO = 0xFF877490u, SW_YES = 0xFF876A40u, DEB = 0xFF86B600u, DEB_R = 0xFF86B650u,
                   DEB_NO = 0xFF86BD60u, DEB_YES = 0xFF86B660u;
}
Probe p_start_no("CREATE_SWEAT / react_debris: not this time"), p_start_yes("CREATE_SWEAT / react_debris: yes (the original)");
bool starts_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace starts;
    switch (at) {
    case SWEAT: {
        LEAF_BLK(SWEAT, 3);
        c->r[A14] = mov_ld(c, 0x011B46E0u, 0);                      // NUM_OPPS
        gsp_sub(c, c->r[A14], 3, 0);
        if (c->z) return sp_sucide(c, blk, SW_NO);
        LEAF_BLK(SW_RND, 2);
        c->r[A0] = mov_ld(c, c->r[A8] + 0x10, 0);
        call_original(c, RNDPER_A, SW_R);
        return false;
    }
    case SW_R:
        LEAF_BLK(SW_R, 1);
        if (c->c || c->z) {                                         // jrls NO_DO_SWEAT
            hit(p_start_no);
            return sp_sucide(c, blk, SW_NO);
        }
        hit(p_start_yes);
        continue_original(c, SW_YES);
        return false;
    case DEB:
        LEAF_BLK(DEB, 2);
        c->r[A0] = mov_ld(c, c->r[A8], 0);
        call_original(c, RNDPER_A, DEB_R);
        return false;
    case DEB_R:
        LEAF_BLK(DEB_R, 1);
        if (c->c || c->z) {                                         // jrls #die
            hit(p_start_no);
            return sp_sucide(c, blk, DEB_NO);
        }
        hit(p_start_yes);
        continue_original(c, DEB_YES);
        return false;
    case DEB_NO:
        return sp_sucide(c, blk, DEB_NO);
    default:
        return false;
    }
}
template <uint32_t A>
bool starts_entry(gsp_t *c, Blocks &blk) { return starts_at(c, blk, A); }

// SPECIAL __blk254 #loop: the stars over a dazed wrestler (a9 = him, a8 = the stars, a10 = the frame table, a11 =
// ticks of this frame): while STARS_FLAG, each tick; on the ground the stars go behind or in front of him; the next
// frame (change_image_local). STARS_FLAG off: deleted, SUCIDE.
namespace st {
constexpr uint32_t LOOP = 0xFF858450u, WAKE = 0xFF858490u, NOCK = 0xFF858600u, CNT = 0xFF858610u, OK = 0xFF858660u,
                   R_IMG = 0xFF858690u, DIE = 0xFF8586A0u, DIE2 = 0xFF8586D0u, CHANGE_IMAGE_LOCAL = 0xFF85EDB0u;
}
Probe p_stars("stars: a tick");
// SPECIAL change_image_local (a0 = the image, a8 = the object): OIMG, OSIZE, OSAG, the display offsets and the low
// byte of OCTRL (z compression, bits per pixel) from the image.
bool change_image_local(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(st::CHANGE_IMAGE_LOCAL, 9);
    gsp_st(c, c->r[A8] + 0x170, 1, c->r[A0]);                       // OIMG
    gsp_st(c, c->r[A8] + 0x130, 1, gsp_ld(c, c->r[A0], 1));         // OSIZE
    gsp_st(c, c->r[A8] + 0x110, 1, gsp_ld(c, c->r[A0] + 0x40, 1));  // OSAG <- ISAG
    c->r[A1] = mov_ld(c, c->r[A0] + 0x20, 0);                       // IANIOFFX
    gsp_st(c, c->r[A8] + 0x220, 0, c->r[A1]);                       // ODXOFF
    c->r[A1] = mov_ld(c, c->r[A0] + 0x30, 0);                       // IANIOFFY
    gsp_st(c, c->r[A8] + 0x230, 0, c->r[A1]);                       // ODYOFF
    gsp_wr(c, c->r[A8] + 0xF7, 8, gsp_sext(gsp_rd(c, c->r[A0] + 0x67, 8), 8));   // movb ICTRL+7 -> OCTRL+7
    leaf_rets(c);
    return true;
}
bool stars_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace st;
    switch (at) {
    case LOOP: break;
    case WAKE: goto wake;
    case NOCK: goto nock;
    case CNT: goto cnt;
    case R_IMG: goto r_img;
    case DIE2: return sp_sucide(c, blk, DIE2);
    default: return false;
    }
    for (;;) {
        LEAF_BLK(LOOP, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        hit(p_stars);
        LEAF_BLK(WAKE, 2);
        c->r[A0] = mov_ld(c, c->r[A9] + 0x7F0, 0);                  // STARS_FLAG
        if (c->z) {
            LEAF_BLK(DIE, 1);
            call_original(c, 0xFF803650u, DIE2);                    // DELOBJA8
            return false;
        }
        LEAF_BLK(0xFF8584C0u, 3);
        c->r[A0] = mov_ld(c, c->r[A9] + 0x5C0, 0);                  // PLYRMODE
        gsp_sub(c, c->r[A0], 4, 0);                                 // MODE_ONGROUND
        if (c->z) {
            LEAF_BLK(0xFF858510u, 3);
            c->r[A0] = mov_ld(c, c->r[A9] + 0x4D0, 0);              // NEW_FACING_DIR
            c->z = !(c->r[A0] & 1);                                 // MOVE_UP_BIT
            const bool front = !c->z;
            LEAF_BLK(front ? 0xFF8585B0u : 0xFF858550u, front ? 3 : 4);
            c->r[A0] = mov_ld(c, c->r[A13] + 0x160, 0);             // ZVAL
            c->r[A0] = front ? gsp_add(c, c->r[A0], 1, 0) : gsp_sub(c, c->r[A0], 1, 0);
            gsp_st(c, c->r[A8] + 0xD0, 0, c->r[A0]);                // OZPOS
        }
    nock:
        LEAF_BLK(NOCK, 1);
        if (--c->r[A11] != 0) continue;                             // dsj a11
        for (;;) {
        cnt:
            LEAF_BLK(CNT, 2);
            c->r[A11] = mov_ld(c, c->r[A10], 0);
            c->r[A10] += c->fs[0];
            if (!c->z) break;
            LEAF_BLK(0xFF858630u, 2);
            c->r[A10] = mov_ld(c, c->r[A13] + 0x200, 1);            // STAR_TBL
        }
        LEAF_BLK(OK, 2);
        c->r[A0] = mov_ld(c, c->r[A10], 1);
        c->r[A10] += c->fs[1];
        if (!call_leaf(c, R_IMG, change_image_local)) return false;
    r_img:
        LEAF_BLK(R_IMG, 1);                                         // jruc #loop
    }
}
template <uint32_t A>
bool stars_entry(gsp_t *c, Blocks &blk) { return stars_at(c, blk, A); }

bool glob_loop_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case GLOB: break;
    case GLOB_WAKE: goto wake;
    case GLOB_R_ANIM: goto r_anim;
    case GLOB_R_CHANGE: goto no_gnd;
    default: return false;
    }
loop:
    LEAF_BLK(GLOB, 2);                                              // glob_loop: SLEEPK 1
    c->r[A0] = 1;                                                   // movk
    call_original(c, PRCSLP_A, GLOB_WAKE);
    return false;
wake:
    hit(p_glob);
    LEAF_BLK(GLOB_WAKE, 1);
    if (!call_leaf(c, 0xFF8798F0u, sp_velocity_add)) return false;
    LEAF_BLK(0xFF8798F0u, 1);
    if (!call_leaf(c, 0xFF879910u, sp_update_pos_single)) return false;
    LEAF_BLK(0xFF879910u, 1);
    if (!call_leaf(c, GLOB_R_ANIM, sp_animate)) return false;
r_anim:
    LEAF_BLK(GLOB_R_ANIM, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YVEL, 1);
    if (!c->z) {
        LEAF_BLK(0xFF879960u, 4);
        c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YPOSINT, 0);
        c->r[A1] = mov_ld(c, c->r[A13] + SP_GROUND_Y + 0x10, 0);
        gsp_sub(c, c->r[A0], c->r[A1], 0);
        if (!is_gt(c)) {
            hit(p_glob_gnd);
            LEAF_BLK(0xFF8799C0u, 11);
            c->r[A1] = gsp_sll(c, c->r[A1], 16);
            gsp_st(c, c->r[A13] + SP_OBJ_YPOS, 1, c->r[A1]);
            c->r[A0] = 0;
            c->z = 1;
            gsp_st(c, c->r[A13] + SP_OBJ_YVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_OBJ_XVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_OBJ_ZVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_GRAVITY, 1, c->r[A0]);
            c->r[A0] = mov(c, SPLASH_A);
            c->r[A14] = mov_ld(c, ROLLING_COUNT, 0);
            c->r[A14] = gsp_srl(c, c->r[A14], 1);
            if (c->c) {
                LEAF_BLK(0xFF879B00u, 1);
                c->r[A0] = mov(c, SPLASH_B);
            }
            LEAF_BLK(0xFF879B30u, 1);
            if (!call_leaf(c, GLOB_R_CHANGE, sp_change_anim)) return false;
        }
    }
no_gnd:
    LEAF_BLK(GLOB_R_CHANGE, 2);                                     // #no_gnd
    c->r[A0] = mov_ld(c, c->r[A13] + SP_DIE, 0);
    if (c->z) goto loop;
    hit(p_glob_die);
    return sp_end_entry<GLOB_DIE>(c, blk);
}

bool debris_loop_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case DEB_LP: break;
    case DEB_R_HITGND: goto r_hitgnd;
    case DEB_WAKE: goto wake;
    case DEB_R_ANIM: goto r_anim;
    default: return false;
    }
lp:
    hit(p_deb);
    LEAF_BLK(DEB_LP, 1);
    if (!call_leaf(c, 0xFF86D5F0u, sp_velocity_add)) return false;
    LEAF_BLK(0xFF86D5F0u, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_HITGND_CODE, 1);
    if (c->r[A0] == SP_STANDARD_BOUNCE) {                           // call a0
        if (!call_leaf(c, DEB_R_HITGND, sp_standard_bounce)) return false;
    } else {
        hit(p_deb_other);
        call_original(c, c->r[A0], DEB_R_HITGND);
        return false;
    }
r_hitgnd:
    LEAF_BLK(DEB_R_HITGND, 1);
    if (!call_leaf(c, 0xFF86D640u, sp_update_pos)) return false;
    LEAF_BLK(0xFF86D640u, 2);
    c->r[A0] = mov(c, 1);                                           // movi 1: SLEEP 1
    call_original(c, PRCSLP_A, DEB_WAKE);
    return false;
wake:
    LEAF_BLK(DEB_WAKE, 1);
    if (!call_leaf(c, DEB_R_ANIM, sp_animate)) return false;
r_anim:
    LEAF_BLK(DEB_R_ANIM, 3);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_LIFESPAN, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
    if (!c->z) {
        LEAF_BLK(0xFF86D6F0u, 3);
        gsp_st(c, c->r[A13] + SP_LIFESPAN, 0, c->r[A0]);
        c->r[A0] = mov_ld(c, c->r[A13] + SP_DIE, 0);
        if (c->z) goto lp;
    }
    hit(p_deb_die);
    return sp_end_entry<DEB_DIE>(c, blk);
}

// yok_salt_spray's #lp: sp_velocity_add, the object placed (sp_update_pos_single, inline), SLEEPK 1, sp_animate
// (a9 = the animation); on until it dies or is 256 pixels off the middle of the screen (the original from there).
constexpr uint32_t SALT_LP = 0xFF861130u, SALT_POS = 0xFF861150u, SALT_WAKE = 0xFF861430u, SALT_R_ANIM = 0xFF861460u,
                   SALT_DIE = 0xFF861550u, WORLDTLX_INT = 0x01000140u;
Probe p_salt("yok_salt_spray: a tick"), p_salt_end("yok_salt_spray: the end (the original)");
bool salt_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case SALT_LP: break;
    case SALT_POS: goto pos;
    case SALT_WAKE: goto wake;
    case SALT_R_ANIM: goto r_anim;
    default: return false;
    }
lp:
    hit(p_salt);
    LEAF_BLK(SALT_LP, 1);
    if (!call_leaf(c, SALT_POS, sp_velocity_add)) return false;
pos:
    LEAF_BLK(SALT_POS, 5);
    c->r[A8] = mov_ld(c, c->r[A13] + SP_OBJ, 1);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_ZPOS, 1);
    c->r[A0] |= 0x10000000u;
    c->z = c->r[A0] == 0;
    c->r[A14] = mov_ld(c, c->r[A13] + SP_INRING, 0);
    if (!c->z) {
        LEAF_BLK(0xFF8611F0u, 2);
        gsp_sub(c, c->r[A0], 0x15AC0000u, 0);
        if (!is_gt(c)) {
            LEAF_BLK(0xFF861230u, 1);
            c->r[A0] = gsp_sub(c, c->r[A0], 0x01E50000u, 0);
        }
    }
    LEAF_BLK(0xFF861260u, 16);                                      // #inring
    gsp_st(c, c->r[A8] + OZVAL, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OXVAL, 1, gsp_ld(c, c->r[A13] + SP_OBJ_XPOS, 1));
    c->r[A0] = mov(c, Y_SCALE_MULTIPLIER);
    c->r[A1] = mov_ld(c, c->r[A13] + SP_OBJ_ZPOSINT, 0);
    gsp_mpyu(c, A0, A1);
    c->r[A2] = mov(c, c->r[A1]);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YPOS, 1);
    c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
    gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A1]);
    c->r[A7] = mov_ld(c, c->r[A13] + SP_OBJCONTROL, 0);
    c->r[A7] &= 0x3F;
    c->z = c->r[A7] == 0;
    c->fs[0] = 6;
    c->fe[0] = 0;
    gsp_st(c, c->r[A8] + OCTRL, 0, c->r[A7]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    c->r[A0] = 1;                                                   // movk: SLEEPK 1
    call_original(c, PRCSLP_A, SALT_WAKE);
    return false;
wake:
    LEAF_BLK(SALT_WAKE, 2);
    c->r[A0] = mov(c, c->r[A9]);
    if (!call_leaf(c, SALT_R_ANIM, sp_animate)) return false;
r_anim:
    LEAF_BLK(SALT_R_ANIM, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_DIE, 0);
    if (c->z) {
        LEAF_BLK(0xFF861490u, 7);
        c->r[A0] = mov_ld(c, WORLDTLX_INT, 0);
        c->r[A0] = gsp_add(c, c->r[A0], 200, 0);
        c->r[A1] = mov_ld(c, c->r[A13] + 0x110, 0);                 // SP_OBJ_XPOSINT
        c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
        c->r[A0] = abs_(c, c->r[A0]);
        gsp_sub(c, c->r[A0], 256, 0);
        if (is_lt(c)) goto lp;
    }
    hit(p_salt_end);
    continue_original(c, SALT_DIE);
    return false;
}
template <uint32_t A>
bool salt_entry(gsp_t *c, Blocks &blk)
{
    return salt_at(c, blk, A);
}

// create_bucket_salt's process #salt_from_bucket (a10 = Yokozuna): while his DEBRIS_X is set, every 2 ticks a salt
// particle (impact_proc2, one of 4 animations at random) placed at his hand with a random velocity; at DEBRIS_X 0,
// no_debris = 0 and SUCIDE.
constexpr uint32_t SB_LP = 0xFF85AE00u, SB_DIE = 0xFF85AE30u, SB_CONTS = 0xFF85AE90u, SB_R_GETPRC = 0xFF85AF10u,
                   SB_R_RND1 = 0xFF85AF60u, SB_R_RND2 = 0xFF85B440u, SB_R_RND3 = 0xFF85B4F0u, SB_WAKE = 0xFF85B580u;
constexpr uint32_t DEBRIS_X = 0xB10, DEBRIS_Y = 0xB20, NO_DEBRIS = 0x010F43E0u, SUCIDE_A = 0xFF8185E0u,
                   IMPACT_PROC2 = 0xFF85C170u, SALT_EXP_TBL = 0xFF85C510u, SALTTR_P = 0xFFD22300u,
                   HCOUNT_A = 0xC00001C0u;
Probe p_sb("salt_from_bucket: a particle"), p_sb_die("salt_from_bucket: done");
bool salt_bucket_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case SB_LP: break;
    case SB_CONTS: goto conts;
    case SB_R_GETPRC: goto r_getprc;
    case SB_R_RND1: goto r_rnd1;
    case SB_R_RND2: goto r_rnd2;
    case SB_R_RND3: goto r_rnd3;
    case SB_WAKE: goto wake;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(SB_LP, 2);
        c->r[A1] = mov_ld(c, c->r[A10] + DEBRIS_X, 0);
        if (c->z) {
            hit(p_sb_die);
            LEAF_BLK(SB_DIE, 2);
            gsp_st(c, NO_DEBRIS, 0, c->r[A1]);
            c->pc = SUCIDE_A;                                       // jauc SUCIDE
            return false;
        }
    conts:
        hit(p_sb);
        LEAF_BLK(SB_CONTS, 3);
        c->r[A1] = mov(c, 0x147);                                   // DEBRIS_PID
        c->r[A7] = mov(c, IMPACT_PROC2);
        if (!call_leaf(c, SB_R_GETPRC, getprc)) return false;
    r_getprc:
        LEAF_BLK(SB_R_GETPRC, 3);
        c->r[A9] = mov(c, c->r[A0]);
        c->r[A0] = 3;                                               // movk
        if (!call_leaf(c, SB_R_RND1, rndrng0)) return false;
    r_rnd1:
        LEAF_BLK(SB_R_RND1, 12);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], SALT_EXP_TBL, 0);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        gsp_st(c, c->r[A9] + 0x100, 1, c->r[A0]);                   // ANIM
        c->r[A0] = mov(c, SALTTR_P);
        gsp_st(c, c->r[A9] + 0x1E0, 1, c->r[A0]);                   // PALLET
        c->r[A4] = mov(c, 0x8102);                                  // DMAWNZ|M_3D
        c->r[A1] = mov_ld(c, c->r[A10] + DEBRIS_X, 0);
        c->r[A0] = mov_ld(c, c->r[A10] + 0x110, 0);                 // OBJ_XPOSINT
        c->r[A14] = mov_ld(c, c->r[A10] + 0x780, 0);                // OBJ_CONTROL
        c->z = !((c->r[A14] >> 4) & 1);                             // B_FLIPH
        if (!c->z) {
            LEAF_BLK(0xFF85B0D0u, 2);
            c->r[A1] = gsp_sub(c, 0, c->r[A1], 0);
            c->r[A4] |= 0x10;                                       // M_FLIPH
            c->z = c->r[A4] == 0;
        }
        LEAF_BLK(0xFF85B110u, 17);                                  // #no_flip2s
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        gsp_st(c, c->r[A9] + 0x120, 1, c->r[A0]);                   // XVAL
        gsp_st(c, c->r[A9] + 0x1B0, 0, c->r[A4]);                   // FLAGS
        c->r[A0] = mov(c, Y_SCALE_MULTIPLIER);
        c->r[A3] = mov_ld(c, c->r[A10] + 0x150, 0);                 // OBJ_ZPOSINT
        gsp_mpyu(c, A0, A3);
        c->r[A0] = mov_ld(c, c->r[A10] + 0x130, 0);                 // OBJ_YPOSINT
        c->r[A14] = mov_ld(c, c->r[A10] + DEBRIS_Y, 0);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A14], 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        c->r[A3] = gsp_sub(c, c->r[A3], c->r[A0], 0);
        gsp_st(c, c->r[A9] + 0x140, 1, c->r[A3]);                   // YVAL
        c->r[A0] = mov_ld(c, c->r[A10] + 0x150, 0);
        c->r[A0] |= 0x1000;
        c->z = c->r[A0] == 0;
        c->r[A14] = mov_ld(c, c->r[A10] + 0x560, 0);                // INRING
        if (!c->z) {
            LEAF_BLK(0xFF85B2D0u, 2);
            gsp_sub(c, c->r[A0], 0x15AC0000u, 0);
            if (!is_gt(c)) {
                LEAF_BLK(0xFF85B310u, 1);
                c->r[A0] = gsp_sub(c, c->r[A0], 0x01E50000u, 0);
            }
        }
        LEAF_BLK(0xFF85B340u, 4);                                   // #inring2s
        c->r[A2] = mov(c, c->r[A0]);
        c->r[A1] = in_word(c, kInHcount, HCOUNT_A);
        c->z = !(c->r[A1] & 1);
        if (!c->z) {
            LEAF_BLK(0xFF85B3A0u, 1);
            c->r[A2] = gsp_add(c, c->r[A2], 5, 0);
        }
        LEAF_BLK(0xFF85B3C0u, 3);                                   // #ok2s
        gsp_st(c, c->r[A9] + 0x160, 0, c->r[A2]);                   // ZVAL
        c->r[A0] = mov(c, 0x20000);
        if (!call_leaf(c, SB_R_RND2, rndrng0)) return false;
    r_rnd2:
        LEAF_BLK(SB_R_RND2, 4);
        c->r[A0] = gsp_sub(c, c->r[A0], 0x10000, 0);
        gsp_st(c, c->r[A9] + 0x170, 1, c->r[A0]);                   // XVEL
        c->r[A0] = mov(c, 0x20000);
        if (!call_leaf(c, SB_R_RND3, rndrng0)) return false;
    r_rnd3:
        LEAF_BLK(SB_R_RND3, 4);
        c->r[A0] = gsp_sub(c, c->r[A0], 0x10000, 0);
        gsp_st(c, c->r[A9] + 0x190, 1, c->r[A0]);                   // YVEL
        c->r[A0] = 2;                                               // SLEEPK 2
        call_original(c, PRCSLP_A, SB_WAKE);
        return false;
    wake:
        LEAF_BLK(SB_WAKE, 1);                                       // jruc #salt_from_bucket
    }
}
template <uint32_t A>
bool salt_bucket_entry(gsp_t *c, Blocks &blk)
{
    return salt_bucket_at(c, blk, A);
}

// The sweat process's #lp2 (SPECIAL __blk1166): SLEEPK 2, sp_velocity_add, sp_update_pos_single, sp_animate, until
// it dies (DELOBJ, DIE: the original).
constexpr uint32_t SW_LP = 0xFF877370u, SW_WAKE = 0xFF8773B0u, SW_R_ANIM = 0xFF877410u, SW_DIE = 0xFF877440u;
bool sweat_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == SW_WAKE) goto wake;
    if (at == SW_R_ANIM) goto r_anim;
    for (;;) {
        LEAF_BLK(SW_LP, 2);                                         // #lp2: SLEEPK 2
        c->r[A0] = 2;
        call_original(c, PRCSLP_A, SW_WAKE);
        return false;
    wake:
        LEAF_BLK(SW_WAKE, 1);
        if (!call_leaf(c, 0xFF8773D0u, sp_velocity_add)) return false;
        LEAF_BLK(0xFF8773D0u, 1);
        if (!call_leaf(c, 0xFF8773F0u, sp_update_pos_single)) return false;
        LEAF_BLK(0xFF8773F0u, 1);
        if (!call_leaf(c, SW_R_ANIM, sp_animate)) return false;
    r_anim:
        LEAF_BLK(SW_R_ANIM, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + SP_DIE, 0);
        if (!c->z) {
            return sp_end_entry<SW_DIE_A>(c, blk);
        }
    }
}
template <uint32_t A>
bool sweat_entry(gsp_t *c, Blocks &blk)
{
    return sweat_at(c, blk, A);
}

template <uint32_t A>
bool glob_entry(gsp_t *c, Blocks &blk)
{
    return glob_loop_at(c, blk, A);
}
template <uint32_t A>
bool debris_entry(gsp_t *c, Blocks &blk)
{
    return debris_loop_at(c, blk, A);
}
bool sp_animate_after_pal(gsp_t *c, Blocks &blk)
{
    return sp_animate_at(c, blk, SPA_R_PAL);
}

}  // namespace

bool register_particles(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"sp_velocity_add", SP_VELOCITY_ADD}, {"sp_standard_bounce", SP_STANDARD_BOUNCE},
        {"sp_update_pos", SP_UPDATE_POS}, {"sp_update_pos_single", SP_UPDATE_POS_SINGLE},
        {"sp_change_anim", SP_CHANGE_ANIM}, {"sp_animate", SP_ANIMATE}, {"pal_getf", PAL_GETF}, {"PRCSLP", PRCSLP_A},
        {"glob_loop", GLOB}, {"SPLASH_A", SPLASH_A}, {"SPLASH_B", SPLASH_B}, {"PCNT", PCNT_A},
        {"ROLLING_COUNT", ROLLING_COUNT}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("SPECIAL.ASM (particles) is not laid out as expected: ") + name;
            return false;
        }
    if (!register_leaves(sym, error, {{"sp_velocity_add", SP_VELOCITY_ADD, leaf_entry<sp_velocity_add>},
                                      {"sp_standard_bounce", SP_STANDARD_BOUNCE, leaf_entry<sp_standard_bounce>},
                                      {"sp_update_pos", SP_UPDATE_POS, leaf_entry<sp_update_pos>},
                                      {"sp_update_pos_single", SP_UPDATE_POS_SINGLE, leaf_entry<sp_update_pos_single>},
                                      {"sp_change_anim", SP_CHANGE_ANIM, leaf_entry<sp_change_anim>},
                                      {"sp_animate", SP_ANIMATE, leaf_entry<sp_animate>},
                                      {"glob_loop", GLOB, leaf_entry<glob_entry<GLOB>>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {SPA_R_PAL, leaf_entry<sp_animate_after_pal>},
        {GLOB_WAKE, leaf_entry<glob_entry<GLOB_WAKE>>},
        {GLOB_R_ANIM, leaf_entry<glob_entry<GLOB_R_ANIM>>},
        {GLOB_R_CHANGE, leaf_entry<glob_entry<GLOB_R_CHANGE>>},
        {DEB_LP, leaf_entry<debris_entry<DEB_LP>>},
        {DEB_R_HITGND, leaf_entry<debris_entry<DEB_R_HITGND>>},
        {DEB_WAKE, leaf_entry<debris_entry<DEB_WAKE>>},
        {DEB_R_ANIM, leaf_entry<debris_entry<DEB_R_ANIM>>},
        {SALT_LP, leaf_entry<salt_entry<SALT_LP>>},
        {SW_LP, leaf_entry<sweat_entry<SW_LP>>},
        {SW_WAKE, leaf_entry<sweat_entry<SW_WAKE>>},
        {SW_R_ANIM, leaf_entry<sweat_entry<SW_R_ANIM>>},
        {SALT_POS, leaf_entry<salt_entry<SALT_POS>>},
        {SALT_WAKE, leaf_entry<salt_entry<SALT_WAKE>>},
        {SALT_R_ANIM, leaf_entry<salt_entry<SALT_R_ANIM>>},
        {GLOB_DIE, leaf_entry<sp_end_entry<GLOB_DIE>>},
        {st::LOOP, leaf_entry<stars_entry<st::LOOP>>},
        {st::WAKE, leaf_entry<stars_entry<st::WAKE>>},
        {st::NOCK, leaf_entry<stars_entry<st::NOCK>>},
        {st::CNT, leaf_entry<stars_entry<st::CNT>>},
        {st::R_IMG, leaf_entry<stars_entry<st::R_IMG>>},
        {st::DIE2, leaf_entry<stars_entry<st::DIE2>>},
        {starts::SWEAT, leaf_entry<starts_entry<starts::SWEAT>>},
        {starts::SW_R, leaf_entry<starts_entry<starts::SW_R>>},
        {starts::DEB, leaf_entry<starts_entry<starts::DEB>>},
        {starts::DEB_R, leaf_entry<starts_entry<starts::DEB_R>>},
        {starts::DEB_NO, leaf_entry<starts_entry<starts::DEB_NO>>},
        {eyes::LP4, leaf_entry<eyes_entry<eyes::LP4>>},
        {eyes::WAKE, leaf_entry<eyes_entry<eyes::WAKE>>},
        {eyes::R_VEL, leaf_entry<eyes_entry<eyes::R_VEL>>},
        {eyes::R_POS, leaf_entry<eyes_entry<eyes::R_POS>>},
        {eyes::R_ANIM, leaf_entry<eyes_entry<eyes::R_ANIM>>},
        {eyes::BOUNCE, leaf_entry<eyes_entry<eyes::BOUNCE>>},
        {eyes::NO_GND2, leaf_entry<eyes_entry<eyes::NO_GND2>>},
        {eyes::END, leaf_entry<eyes_entry<eyes::END>>},
        {eyes::END2, leaf_entry<eyes_entry<eyes::END2>>},
        {GLOB_DIE2, leaf_entry<sp_end_entry<GLOB_DIE2>>},
        {DEB_DIE, leaf_entry<sp_end_entry<DEB_DIE>>},
        {DEB_DIE2, leaf_entry<sp_end_entry<DEB_DIE2>>},
        {DEB_DIE3, leaf_entry<sp_end_entry<DEB_DIE3>>},
        {SW_DIE_A, leaf_entry<sp_end_entry<SW_DIE_A>>},
        {SW_DIE2, leaf_entry<sp_end_entry<SW_DIE2>>},
        {SB_LP, leaf_entry<salt_bucket_entry<SB_LP>>},
        {SB_CONTS, leaf_entry<salt_bucket_entry<SB_CONTS>>},
        {SB_R_GETPRC, leaf_entry<salt_bucket_entry<SB_R_GETPRC>>},
        {SB_R_RND1, leaf_entry<salt_bucket_entry<SB_R_RND1>>},
        {SB_R_RND2, leaf_entry<salt_bucket_entry<SB_R_RND2>>},
        {SB_R_RND3, leaf_entry<salt_bucket_entry<SB_R_RND3>>},
        {SB_WAKE, leaf_entry<salt_bucket_entry<SB_WAKE>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "particles (a loop, or a return into one)")) {
            error = "cannot register native particle entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native

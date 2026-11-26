// Processes that mostly have nothing to do in a tick: their "nothing" path natively (the check, then the sleep);
// anything to do goes on in the original.
//  - DCSSOUND.ASM ANNOUNCE_VOICE: the announcer queue empty (NEXT = CURRENT): SLOOP 1;
//  - LIFEBAR.ASM SHIFT_BARS_IN_Z_MOTION: the life bars already on the side of ZFLIP_POS_VAR the world is: SLOOP 4.
#include "native/native.h"
#include "game/objects.h"

#include <utility>

namespace wwf::native {

static bool beginobjp_leaf(gsp_t *c, Blocks &)
{
    if (!game::begin_palette_object(c)) return false;
    leaf_rets(c);
    return true;
}

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t PRCLSP_A = 0xFF818490u;
constexpr uint32_t ANNOUNCE_VOICE = 0xFF8AFDD0u, AV_SOMETHING = 0xFF8AFE50u, AV_NOTHING = 0xFF8B0060u,
                   NEXT_ANN_QUEUE = 0x011171D0u, CURRENT_ANN_QUEUE = 0x011171F0u;
constexpr uint32_t SHIFT_BARS = 0xFF99D270u, SB_FWD = 0xFF99D330u, SB_BACK = 0xFF99D440u, SB_DONE = 0xFF99D4A0u,
                   WORLDTLY = 0x01000150u, ZFLIP_POS_VAR = 0x01163EB0u, LAST_FLIP = 0x01163E50u;

Probe p_av_idle("ANNOUNCE_VOICE: nothing queued"), p_av_go("ANNOUNCE_VOICE: a call queued");
Probe p_sb_idle("SHIFT_BARS_IN_Z_MOTION: no change"), p_sb_go("SHIFT_BARS_IN_Z_MOTION: shift (the original)");

// The announcer queue's next call: < 0E0h: a sound effect (DO_TRIPLE_SOUND: triple_sound), else an announcer call
// (announcer_sound); the endless sound stopped first; then sleep the call's length (a0 from the call) and look again.
// A negative entry (TIME_TO_DIE): the original.
namespace av {
constexpr uint32_t NRQ2 = 0xFF8AFEE0u, R_FAKE = 0xFF8AFF60u, R_ANN = 0xFF8AFF90u, WAKE = 0xFF8AFFC0u,
                   DTS = 0xFF8AFFD0u, R_FAKE2 = 0xFF8AFFF0u, R_TRIPLE = 0xFF8B0020u, WAKE2 = 0xFF8B0050u,
                   TIME_TO_DIE = 0xFF8B00D0u, ANNOUNCE_QUEUE = 0x01116F50u;
}
Probe p_av_voice("ANNOUNCE_VOICE: an announcer call"), p_av_triple("ANNOUNCE_VOICE: a sound effect"),
    p_av_die("ANNOUNCE_VOICE: TIME_TO_DIE (the original)");
bool announce_voice_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace av;
    switch (at) {
    case ANNOUNCE_VOICE: break;
    case AV_SOMETHING: goto something;
    case NRQ2: goto nrq2;
    case R_FAKE: goto r_fake;
    case R_ANN: goto r_ann;
    case WAKE: goto top;
    case R_FAKE2: goto r_fake2;
    case R_TRIPLE: goto r_triple;
    case WAKE2: goto top;
    case AV_NOTHING: goto nothing;
    default: return false;
    }
top:
    if (at == WAKE || at == WAKE2) {
        LEAF_BLK(at, 1);                                            // jruc ANNOUNCE_VOICE
        at = ANNOUNCE_VOICE;
    }
    LEAF_BLK(ANNOUNCE_VOICE, 4);
    c->r[A1] = mov_ld(c, NEXT_ANN_QUEUE, 1);
    c->r[A2] = mov_ld(c, CURRENT_ANN_QUEUE, 1);
    gsp_sub(c, c->r[A2], c->r[A1], 0);
    if (!c->z) {
        hit(p_av_go);
    something:
        LEAF_BLK(AV_SOMETHING, 2);
        c->r[A0] = mov_ld(c, c->r[A2], 0);
        c->r[A2] += c->fs[0];
        if (c->n) {
            hit(p_av_die);
            continue_original(c, TIME_TO_DIE);
            return false;
        }
        LEAF_BLK(0xFF8AFE70u, 2);
        gsp_sub(c, c->r[A2], NEXT_ANN_QUEUE, 0);                    // EOF_ANNOUNCE_QUEUE
        if (c->z) {
            LEAF_BLK(0xFF8AFEB0u, 1);
            c->r[A2] = mov(c, ANNOUNCE_QUEUE);
        }
    nrq2:
        LEAF_BLK(NRQ2, 3);
        gsp_st(c, CURRENT_ANN_QUEUE, 1, c->r[A2]);
        gsp_sub(c, c->r[A0], 0xE0, 0);
        if (is_lt(c)) {
            hit(p_av_triple);
            LEAF_BLK(DTS, 1);
            if (!call_leaf(c, R_FAKE2, find_and_kill_endless)) return false;
        r_fake2:
            LEAF_BLK(R_FAKE2, 1);
            if (!call_leaf(c, R_TRIPLE, triple_sound)) return false;
        r_triple:
            LEAF_BLK(R_TRIPLE, 1);
            call_original(c, 0xFF818480u, WAKE2);
            return false;
        }
        hit(p_av_voice);
        LEAF_BLK(0xFF8AFF40u, 1);
        if (!call_leaf(c, R_FAKE, find_and_kill_endless)) return false;
    r_fake:
        LEAF_BLK(R_FAKE, 1);
        if (!call_leaf(c, R_ANN, announcer_sound)) return false;
    r_ann:
        LEAF_BLK(R_ANN, 1);
        call_original(c, 0xFF818480u, WAKE);
        return false;
    }
nothing:
    hit(p_av_idle);
    LEAF_BLK(AV_NOTHING, 3);                                        // NOTHING_TO_DO_NOW: SLOOP 1,ANNOUNCE_VOICE
    c->r[A0] = 1;
    c->r[A7] = mov(c, ANNOUNCE_VOICE);
    c->pc = PRCLSP_A;
    return false;
}
bool announce_voice(gsp_t *c, Blocks &blk) { return announce_voice_at(c, blk, ANNOUNCE_VOICE); }
template <uint32_t A>
bool announce_voice_entry(gsp_t *c, Blocks &blk) { return announce_voice_at(c, blk, A); }

bool shift_bars(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SHIFT_BARS, 4);
    c->r[A0] = mov_ld(c, WORLDTLY, 1);
    c->r[A1] = mov_ld(c, ZFLIP_POS_VAR, 1);
    gsp_sub(c, c->r[A0], c->r[A1], 0);
    if (!is_lt(c)) {
        LEAF_BLK(0xFF99D2F0u, 2);
        c->r[A0] = mov_ld(c, LAST_FLIP, 0);
        if (c->z) {
            hit(p_sb_go);
            continue_original(c, SB_FWD);
            return false;
        }
    } else {
        LEAF_BLK(0xFF99D400u, 2);                                   // CHECK_IF_WE_ALREADY_FLIPPED_BACK
        c->r[A0] = mov_ld(c, LAST_FLIP, 0);
        if (!c->z) {
            hit(p_sb_go);
            continue_original(c, SB_BACK);
            return false;
        }
    }
    hit(p_sb_idle);
    LEAF_BLK(SB_DONE, 3);                                           // YES_WE_DID: SLOOP 4,SHIFT_BARS_IN_Z_MOTION
    c->r[A0] = 4;
    c->r[A7] = mov(c, SHIFT_BARS);
    c->pc = PRCLSP_A;
    return false;
}

// ---- SPECIAL.ASM special_ani (a JSRP subroutine: the return address on the a12 stack, RETP = mmfm a12,a7 / exgpc
// a7): a11 ticks of the frame count down; then the next (ticks, image) from a10 onto object a8; 0 ticks: the object
// is deleted and the process dies (the original). impact_proc / impact_proc2: SLEEPK 1, (the object's x velocity
// from a9), special_ani, again.
constexpr uint32_t SPECIAL_ANI = 0xFF85EBA0u, SA_CONT = 0xFF85ED20u, SA_DIE = 0xFF85ED50u, PRCSLP_A = 0xFF818480u;
constexpr uint32_t IP2_LOOP = 0xFF85C1A0u, IP2_WAKE = 0xFF85C1E0u, IP2_BACK = 0xFF85C250u, IP_LOOP = 0xFF85C290u,
                   IP_WAKE = 0xFF85C2D0u, IP_BACK = 0xFF85C380u;
Probe p_sa("special_ani: a tick"), p_sa_frame("special_ani: the next frame"), p_sa_die("special_ani: the end (the original)");
// Runs special_ani; true: RETP done (pc = the return address), false: stopped or the end (the original).
bool special_ani(gsp_t *c, Blocks &blk)
{
    hit(p_sa);
    LEAF_BLK(SPECIAL_ANI, 2);
    c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);
    if (c->z) {
        LEAF_BLK(0xFF85EBC0u, 2);
        c->r[A11] = mov_ld(c, c->r[A10], 0);
        c->r[A10] += c->fs[0];
        if (c->z) {
            hit(p_sa_die);
            LEAF_BLK(SA_DIE, 1);                                    // #die: DELOBJA8, DIE
            call_original(c, 0xFF803650u, SA_DIE + 0x30);
            return false;
        }
        hit(p_sa_frame);
        LEAF_BLK(0xFF85EBE0u, 9);
        c->r[A0] = mov_ld(c, c->r[A10], 1);
        c->r[A10] += c->fs[1];
        gsp_st(c, c->r[A8] + 0x170, 1, c->r[A0]);                   // OIMG
        gsp_st(c, c->r[A8] + 0x130, 1, gsp_ld(c, c->r[A0], 1));     // OSIZE
        gsp_st(c, c->r[A8] + 0x110, 1, gsp_ld(c, c->r[A0] + 0x40, 1));  // OSAG
        c->r[A1] = mov_ld(c, c->r[A0] + 0x20, 0);
        gsp_st(c, c->r[A8] + 0x220, 0, c->r[A1]);                   // ODXOFF
        c->r[A1] = mov_ld(c, c->r[A0] + 0x30, 0);
        gsp_st(c, c->r[A8] + 0x230, 0, c->r[A1]);                   // ODYOFF
        gsp_wr(c, c->r[A8] + 0xF7, 8, gsp_sext(gsp_rd(c, c->r[A0] + 0x67, 8), 8));
    }
    LEAF_BLK(SA_CONT, 2);                                           // #cont: RETP
    const uint32_t t = gsp_rd(c, c->r[A12], 32);
    c->r[A12] += 32;
    c->r[A7] = SA_DIE;                                              // exgpc a7
    c->pc = t;
    return true;
}
bool sa_die_rest(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SA_DIE + 0x30, 1);
    c->pc = 0xFF8185E0u;                                            // jauc SUCIDE
    return false;
}
bool special_ani_entry(gsp_t *c, Blocks &blk)
{
    if (!special_ani(c, blk)) return false;
    return false;                                                   // pc set: on through the dispatcher
}

bool impact_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    const bool two = at == IP2_LOOP || at == IP2_WAKE || at == IP2_BACK;
    const uint32_t loop = two ? IP2_LOOP : IP_LOOP, wake = two ? IP2_WAKE : IP_WAKE, back = two ? IP2_BACK : IP_BACK;
    if (at == wake) goto w;
    if (at == back) goto b;
    for (;;) {
        LEAF_BLK(loop, 2);                                          // SLEEPK 1
        c->r[A0] = 1;
        call_original(c, PRCSLP_A, wake);
        return false;
    w:
        LEAF_BLK(wake, two ? 4 : 6);
        if (!two) {
            c->r[A0] = mov_ld(c, c->r[A9] + 0x2D0, 1);              // OBJ_XVEL
            gsp_st(c, c->r[A8] + 0x20, 1, c->r[A0]);                // OXVEL
        }
        c->r[A7] = wake + (two ? 0x10 : 0x50);                      // getpc a7
        c->r[A7] = gsp_add(c, c->r[A7], 0x60, 0);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);                          // JSRP special_ani
        if (!special_ani(c, blk)) return false;
        if (c->pc != back) return false;
    b:
        LEAF_BLK(back, 1);                                          // jruc #loop
    }
}
template <uint32_t A>
bool impact_entry(gsp_t *c, Blocks &blk)
{
    return impact_at(c, blk, A);
}

// begin_ani: the object from the creator's parameters (a13 = them: ANIM, PALLET, XVAL, YVAL, ZVAL, FLAGS, XVEL,
// YVEL), a11 = the first frame's ticks, a10 = the animation after it (BEGINOBJP). impact_proc(2) start with it
// (a9 = a10, the creator) and fall into their loop.
constexpr uint32_t BEGIN_ANI = 0xFF85EA20u, BA_R_BEGIN = 0xFF85EB90u, IMPACT_PROC2 = 0xFF85C170u,
                   IMPACT_PROC = 0xFF85C260u;
bool begin_ani(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BEGIN_ANI, 13);
    c->r[A10] = mov_ld(c, c->r[A13] + 0x100, 1);                    // ANIM
    c->r[A0] = mov_ld(c, c->r[A13] + 0x1E0, 1);                     // PALLET
    c->r[16] = mov(c, c->r[A0]);                                    // b0
    c->r[A0] = mov_ld(c, c->r[A13] + 0x120, 1);                     // XVAL
    c->r[A1] = mov_ld(c, c->r[A13] + 0x140, 1);                     // YVAL
    c->r[A3] = mov_ld(c, c->r[A13] + 0x160, 0);                     // ZVAL
    c->r[A4] = mov_ld(c, c->r[A13] + 0x1B0, 0);                     // FLAGS
    c->r[A5] = 0;                                                   // clr
    c->z = 1;
    c->r[A6] = mov_ld(c, c->r[A13] + 0x170, 1);                     // XVEL
    c->r[A7] = mov_ld(c, c->r[A13] + 0x190, 1);                     // YVEL
    c->r[A11] = mov_ld(c, c->r[A10], 0);
    c->r[A10] += c->fs[0];
    c->r[A2] = mov_ld(c, c->r[A10], 1);
    c->r[A10] += c->fs[1];
    if (!call_leaf(c, BA_R_BEGIN, beginobjp_leaf)) return false;
    LEAF_BLK(BA_R_BEGIN, 1);
    leaf_rets(c);
    return true;
}
bool begin_ani_after(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BA_R_BEGIN, 1);
    leaf_rets(c);
    return true;
}
template <bool TWO>
bool impact_start(gsp_t *c, Blocks &blk)
{
    const uint32_t loop = TWO ? IP2_LOOP : IP_LOOP;
    LEAF_BLK(TWO ? IMPACT_PROC2 : IMPACT_PROC, 2);
    c->r[A9] = mov(c, c->r[A10]);
    if (!call_leaf(c, loop, begin_ani)) return false;
    return impact_at(c, blk, loop);
}

// ---- WRESTLE2.ASM any_opp_outside: C set when a live opponent of a13 is outside the ring (a0 past his process_ptrs
// slot). ck_climb_out_side: the checks before climbing out through the
// side ropes (not attached / running / holding overhead, an opponent outside who is not climbing through, near the
// middle of the side, not uninterruptible); climbing out itself: the original.
constexpr uint32_t ANY_OPP_OUTSIDE = 0xFF846870u, CK_CLIMB_OUT_SIDE = 0xFF835CF0u, CCOS_DONE = 0xFF8364B0u,
                   CCOS_CLIMB = 0xFF835EE0u, PROCESS_PTRS = 0x010F2A60u;
Probe p_aoo_yes("any_opp_outside: yes"), p_aoo_no("any_opp_outside: no");
Probe p_ccos_no("ck_climb_out_side: not now"), p_ccos_climb("ck_climb_out_side: climb (the original)");
bool any_opp_outside(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ANY_OPP_OUTSIDE, 4);
    push_l(c, c->r[A3]);
    c->r[A0] = mov(c, PROCESS_PTRS);
    c->r[A1] = mov(c, 7);                                           // NUM_WRES
    c->r[A2] = mov_ld(c, c->r[A13] + 0x5B0, 0);                     // PLYR_SIDE
    do {
        LEAF_BLK(0xFF8468F0u, 2);                                   // #lp0
        c->r[A3] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        if (c->z) goto nxt0;
        LEAF_BLK(0xFF846910u, 3);
        c->r[A14] = mov_ld(c, c->r[A3] + 0x5B0, 0);
        gsp_sub(c, c->r[A2], c->r[A14], 0);
        if (c->z) goto nxt0;
        LEAF_BLK(0xFF846950u, 3);
        c->r[A14] = mov_ld(c, c->r[A3] + 0x5C0, 0);                 // PLYRMODE
        gsp_sub(c, c->r[A14], 9, 0);                                // MODE_DEAD
        if (c->z) goto nxt0;
        LEAF_BLK(0xFF8469A0u, 2);
        c->r[A14] = mov_ld(c, c->r[A3] + 0x560, 0);                 // INRING
        if (!c->z) {
            hit(p_aoo_yes);
            LEAF_BLK(0xFF846A10u, 3);                               // #setc
            c->r[A3] = pop_l(c);
            c->c = 1;
            leaf_rets(c);
            return true;
        }
    nxt0:
        LEAF_BLK(0xFF8469D0u, 1);
    } while (--c->r[A1] != 0);
    hit(p_aoo_no);
    LEAF_BLK(0xFF8469E0u, 3);
    c->r[A3] = pop_l(c);
    c->c = 0;
    leaf_rets(c);
    return true;
}

bool ck_climb_out_side_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == 0xFF835DC0u) goto r_aoo;
    LEAF_BLK(CK_CLIMB_OUT_SIDE, 3);
    c->r[A14] = mov_ld(c, c->r[A13] + 0x5C0, 0);                    // PLYRMODE
    gsp_sub(c, c->r[A14], 3, 0);                                    // MODE_ATTACHED
    if (c->z) goto done;
    LEAF_BLK(0xFF835D40u, 2);
    gsp_sub(c, c->r[A14], 1, 0);                                    // MODE_RUNNING
    if (c->z) goto done;
    LEAF_BLK(0xFF835D70u, 2);
    gsp_sub(c, c->r[A14], 0xA, 0);                                  // MODE_OPPOVERHEAD
    if (c->z) goto done;
    LEAF_BLK(0xFF835DA0u, 1);
    if (!call_leaf(c, 0xFF835DC0u, any_opp_outside)) return false;
r_aoo:
    LEAF_BLK(0xFF835DC0u, 1);
    if (!c->c) goto done;
    LEAF_BLK(0xFF835DD0u, 3);
    c->r[A0] = mov_ld(c, c->r[A0] + 0x7E0, 0);                      // CLIMBING_THRU
    gsp_sub(c, c->r[A0], 1, 0);
    if (c->z) goto done;
    LEAF_BLK(0xFF835E20u, 5);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x150, 0);                     // OBJ_ZPOSINT
    c->r[A0] = gsp_sub(c, c->r[A0], 0x4A0, 0);                      // RING_Z_CENTER
    c->r[A0] = abs_(c, c->r[A0]);
    gsp_sub(c, c->r[A0], 0x48, 0);
    if (is_gt(c)) goto done;
    LEAF_BLK(0xFF835EA0u, 3);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x660, 0);                     // ANIMODE
    c->z = !((c->r[A0] >> 2) & 1);                                  // MODE_UNINT_BIT
    if (!c->z) goto done;
    hit(p_ccos_climb);
    continue_original(c, CCOS_CLIMB);
    return false;
done:
    hit(p_ccos_no);
    LEAF_BLK(CCOS_DONE, 1);
    leaf_rets(c);
    return true;
}
// WRESTLE2.ASM maybe_do_flashes: every 5 ticks, while the view is not up high (WORLDTLY > -0x69), nothing; up there:
// START_HI_FLASHES (the original) and 30 ticks. reduce_bog: it dies (the original).
constexpr uint32_t MDF_TOP = 0xFF844DD0u, MDF_WAKE = 0xFF844E10u, MDF_FLASH = 0xFF844EC0u, MDF_DIE = 0xFF844F40u,
                   REDUCE_BOG = 0x010F43F0u;
Probe p_mdf("maybe_do_flashes: a check"), p_mdf_go("maybe_do_flashes: flashes (the original)");
bool mdf_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == MDF_WAKE) goto wake;
    for (;;) {
        LEAF_BLK(MDF_TOP, 2);                                       // #top: SLEEPK 5
        c->r[A0] = 5;
        call_original(c, PRCSLP_A, MDF_WAKE);
        return false;
    wake:
        hit(p_mdf);
        LEAF_BLK(MDF_WAKE, 2);
        c->r[A1] = mov_ld(c, REDUCE_BOG, 0);
        if (!c->z) {
            continue_original(c, MDF_DIE);
            return false;
        }
        LEAF_BLK(0xFF844E50u, 3);
        c->r[A0] = mov_ld(c, WORLDTLY, 1);
        gsp_sub(c, c->r[A0], 0xFF97u << 16, 0);  // [-105,0] (an XY constant, not an address)
        if (!is_gt(c)) {
            hit(p_mdf_go);
            continue_original(c, MDF_FLASH);
            return false;
        }
    }
}
template <uint32_t A>
bool mdf_entry(gsp_t *c, Blocks &blk)
{
    return mdf_at(c, blk, A);
}

template <uint32_t A>
bool ccos_entry(gsp_t *c, Blocks &blk)
{
    return ck_climb_out_side_at(c, blk, A);
}

// UTIL.ASM get_all_buttons_cur2: the buttons held by player 1 or 2 (get_but_val_cur of each, ORed) -> a0, Z if none.
constexpr uint32_t GABC2 = 0xFF814420u, GABC2_R1 = 0xFF814470u, GABC2_R2 = 0xFF8144C0u;
bool gabc2_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == GABC2_R1) goto r1;
    if (at == GABC2_R2) goto r2;
    LEAF_BLK(GABC2, 3);
    c->r[A1] = 0;
    c->z = 1;
    c->r[A0] = 0;
    c->z = 1;
    if (!call_leaf(c, GABC2_R1, get_but_val_cur)) return false;
r1:
    LEAF_BLK(GABC2_R1, 3);
    c->r[A1] |= c->r[A0];
    c->z = c->r[A1] == 0;
    c->r[A0] = 1;                                                   // movk
    if (!call_leaf(c, GABC2_R2, get_but_val_cur)) return false;
r2:
    LEAF_BLK(GABC2_R2, 3);
    c->r[A1] |= c->r[A0];
    c->z = c->r[A1] == 0;
    c->r[A0] = mov(c, c->r[A1]);
    leaf_rets(c);
    return true;
}
bool get_all_buttons_cur2(gsp_t *c, Blocks &blk) { return gabc2_at(c, blk, GABC2); }

// UTIL.ASM get_all_buttons_cur / get_all_sticks_cur (laid out alike): what the players in the game (PSTATUS bits 0,
// 1) hold, ORed -> a0, Z if nothing.
template <uint32_t B, LeafFn GET>
bool get_all_cur(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(B, 4);
    c->r[A1] = 0;
    c->z = 1;
    c->r[A2] = mov_ld(c, 0x010F2260u, 0);                           // PSTATUS
    c->z = !(c->r[A2] & 1);
    if (!c->z) {
        LEAF_BLK(B + 0x60, 2);
        c->r[A0] = 0;
        c->z = 1;
        if (!call_leaf(c, B + 0xA0, GET)) return false;
        LEAF_BLK(B + 0xA0, 1);
        c->r[A1] |= c->r[A0];
        c->z = c->r[A1] == 0;
    }
    LEAF_BLK(B + 0xB0, 2);
    c->z = !((c->r[A2] >> 1) & 1);
    if (!c->z) {
        LEAF_BLK(B + 0xD0, 2);
        c->r[A0] = 1;                                               // movk
        if (!call_leaf(c, B + 0x110, GET)) return false;
        LEAF_BLK(B + 0x110, 1);
        c->r[A1] |= c->r[A0];
        c->z = c->r[A1] == 0;
    }
    LEAF_BLK(B + 0x120, 2);
    c->r[A0] = mov(c, c->r[A1]);
    leaf_rets(c);
    return true;
}
constexpr uint32_t GABC = 0xFF8142E0u, GASC = 0xFF813EC0u;
template <uint32_t A>
bool gabc2_entry(gsp_t *c, Blocks &blk) { return gabc2_at(c, blk, A); }

// ATTRACT.ASM wait_on_butn (JSRP; a10 = ticks): SLEEPK 1 a tick until a button (the volume set, a sound: the
// original) or a10 runs out (RETP).
constexpr uint32_t WOB = 0xFF8D9770u, WOB_WAKE = 0xFF8D97B0u, WOB_R = 0xFF8D97E0u, WOB_BUTN = 0xFF8D97F0u,
                   WOB_NOBUTN = 0xFF8D9A60u, WOB_EXIT = 0xFF8D9A80u;
Probe p_wob("wait_on_butn: a tick"), p_wob_butn("wait_on_butn: a button (the original)");
bool wob_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case WOB: break;
    case WOB_WAKE: goto wake;
    case WOB_R: goto r;
    case WOB_NOBUTN: goto nobutn;
    case WOB_EXIT: goto exit;
    default: return false;
    }
    for (;;) {
        hit(p_wob);
        LEAF_BLK(WOB, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WOB_WAKE);
        return false;
    wake:
        LEAF_BLK(WOB_WAKE, 1);
        if (!call_leaf(c, WOB_R, get_all_buttons_cur2)) return false;
    r:
        LEAF_BLK(WOB_R, 1);
        if (!c->z) {
            hit(p_wob_butn);
            continue_original(c, WOB_BUTN);
            return false;
        }
    nobutn:
        LEAF_BLK(WOB_NOBUTN, 1);
        if (--c->r[A10] == 0) break;                                // dsj a10,#lp
    }
exit:
    LEAF_BLK(WOB_EXIT, 2);                                          // RETP
    {
        const uint32_t t = gsp_rd(c, c->r[A12], 32);
        c->r[A12] += 32;
        c->r[A7] = 0xFF8D9AB0u;                                     // exgpc a7
        c->pc = t;
    }
    return false;
}
template <uint32_t A>
bool wob_entry(gsp_t *c, Blocks &blk) { return wob_at(c, blk, A); }

// WRESTLE2.ASM ck_climb_out_top / ck_climb_out_bot (laid out alike; top first checks B_ZOMBIE): not attached,
// running or holding overhead; an opponent outside (any_opp_outside); near the middle (x); not uninterruptible; at
// the rope (z). Then idiot_check and the climb: the original. Entries: the start and the return of any_opp_outside.
struct Ck {
    uint32_t start, zombie, modes, call, ret, xblk, xmax, unint, zblk, zrope, climb, done;
};
constexpr Ck CK_TOP{0xFF835420u, 0xFF8357B0u, 0xFF835460u, 0xFF835510u, 0xFF835530u, 0xFF835540u, 0xC0,
                    0xFF8355C0u, 0xFF835600u, 0x03FF0000u, 0xFF835660u, 0xFF8357A0u};
constexpr Ck CK_BOT{0xFF834CB0u, 0, 0xFF834CB0u, 0xFF834D60u, 0xFF834D80u, 0xFF834D90u, 0x10D,
                    0xFF834E10u, 0xFF834E50u, 0x05410000u, 0xFF834EB0u, 0xFF834FF0u};
Probe p_ck_no("ck_climb_out_top/bot: not now"), p_ck_climb("ck_climb_out_top/bot: at the rope (the original)");
bool ck_out_at(gsp_t *c, Blocks &blk, const Ck &k, bool after)
{
    if (after) goto ret;
    if (k.zombie) {
        LEAF_BLK(k.start, 3);
        c->r[A14] = mov_ld(c, c->r[A13] + 0xB50, 0);                // STATUS_FLAGS
        c->z = !((c->r[A14] >> 3) & 1);                             // B_ZOMBIE
        if (!c->z) {
            continue_original(c, k.zombie);
            return false;
        }
    }
    LEAF_BLK(k.modes, 3);
    c->r[A14] = mov_ld(c, c->r[A13] + 0x5C0, 0);                    // PLYRMODE
    gsp_sub(c, c->r[A14], 3, 0);                                    // MODE_ATTACHED
    if (c->z) goto done;
    LEAF_BLK(k.modes + 0x50, 2);
    gsp_sub(c, c->r[A14], 1, 0);                                    // MODE_RUNNING
    if (c->z) goto done;
    LEAF_BLK(k.modes + 0x80, 2);
    gsp_sub(c, c->r[A14], 0xA, 0);                                  // MODE_OPPOVERHEAD
    if (c->z) goto done;
    LEAF_BLK(k.call, 1);
    call_original(c, ANY_OPP_OUTSIDE, k.ret);                       // callr any_opp_outside (native there)
    return false;
ret:
    LEAF_BLK(k.ret, 1);
    if (!c->c) goto done;
    LEAF_BLK(k.xblk, 5);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x110, 0);                     // OBJ_XPOSINT
    c->r[A0] = gsp_sub(c, c->r[A0], 0x432, 0);                      // RING_X_CENTER
    c->r[A0] = abs_(c, c->r[A0]);
    gsp_sub(c, c->r[A0], k.xmax, 0);
    if (is_gt(c)) goto done;
    LEAF_BLK(k.unint, 3);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x660, 0);                     // ANIMODE
    c->z = !((c->r[A0] >> 2) & 1);
    if (!c->z) goto done;
    LEAF_BLK(k.zblk, 3);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x140, 1);                     // OBJ_ZPOS
    gsp_sub(c, c->r[A0], k.zrope, 0);
    if (!c->z) goto done;
    hit(p_ck_climb);
    continue_original(c, k.climb);
    return false;
done:
    hit(p_ck_no);
    LEAF_BLK(k.done, 1);
    leaf_rets(c);
    return true;
}
template <bool TOP, bool AFTER>
bool ck_out_entry(gsp_t *c, Blocks &blk) { return ck_out_at(c, blk, TOP ? CK_TOP : CK_BOT, AFTER); }

// ANIM.ASM shadow_proc (a8 = the shadow's parameters, a10 = its image, a11 = the wrestler): a tick later, a shadow
// object under him (BEGINOBJP), kept LIFESPAN ticks, then deleted; SUCIDE.
namespace shd {
constexpr uint32_t START = 0xFF8533A0u, W1 = 0xFF853540u, R_OBJ = 0xFF8535F0u, W2 = 0xFF853630u, END = 0xFF853660u;
}
Probe p_shadow("shadow_proc");
void mm_a12_push(gsp_t *c)
{
    for (int r = A0; r <= A4; r++) {
        c->r[A12] -= 32;
        gsp_wr(c, c->r[A12], 32, c->r[r]);
    }
}
void mm_a12_pop(gsp_t *c)
{
    for (int r = A4; r >= A0; r--) {
        c->r[r] = gsp_rd(c, c->r[A12], 32);
        c->r[A12] += 32;
    }
}
bool shadow_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace shd;
    switch (at) {
    case START: break;
    case W1: goto w1;
    case R_OBJ: goto r_obj;
    case W2: goto w2;
    case END: goto end;
    default: return false;
    }
    hit(p_shadow);
    LEAF_BLK(START, 15);
    c->r[A9] = mov_ld(c, c->r[A8] + 0x30, 0);                       // LIFESPAN
    c->r[A0] = mov(c, 0x3566);                                      // Y_SCALE_MULTIPLIER
    c->r[A1] = mov_ld(c, c->r[A11] + 0x150, 0);                     // OBJ_ZPOSINT
    gsp_mpyu(c, A0, A1);
    c->r[A0] = mov_ld(c, c->r[A11] + 0x130, 0);                     // OBJ_YPOSINT
    c->r[A0] = gsp_sll(c, c->r[A0], 16);
    c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
    c->r[A0] = mov_ld(c, c->r[A11] + 0x100, 1);                     // OBJ_XPOS
    c->r[A2] = mov(c, c->r[A10]);
    c->r[A3] = mov_ld(c, c->r[A11] + 0x160, 1);                     // OBJ_PRIORITY
    c->r[A3] = gsp_srl(c, c->r[A3], 16);
    c->r[A4] = mov_ld(c, c->r[A11] + 0x780, 0);                     // OBJ_CONTROL
    mm_a12_push(c);
    c->r[A0] = mov(c, 1);                                           // SLEEP 1
    call_original(c, PRCSLP_A, W1);
    return false;
w1:
    LEAF_BLK(W1, 7);
    mm_a12_pop(c);
    c->r[A5] = mov_ld(c, c->r[A8], 1);                              // PALETTE
    c->r[16] = mov(c, c->r[A5]);                                    // b0
    c->r[A5] = 0;
    c->z = 1;
    c->r[A6] = 0;
    c->r[A7] = 0;
    if (!call_leaf(c, R_OBJ, beginobjp_leaf)) return false;
r_obj:
    LEAF_BLK(R_OBJ, 2);
    c->r[A0] = mov(c, c->r[A9]);
    call_original(c, PRCSLP_A, W2);
    return false;
w2:
    LEAF_BLK(W2, 1);
    call_original(c, 0xFF803650u, END);                             // DELOBJA8
    return false;
end:
    LEAF_BLK(END, 1);
    c->pc = 0xFF8185E0u;                                            // SUCIDE
    return false;
}
template <uint32_t A>
bool shadow_entry(gsp_t *c, Blocks &blk) { return shadow_at(c, blk, A); }

// AWARD.ASM move_pu_bars_on (JSRP; a8 = side): the powerup bars (LPUBAROID / RPUBAROID) slide in, every object
// with that id moved PU_BAR_VELOCITY each tick (the whole OBJLST walked), until 125 pixels are done; RETP.
namespace pub {
constexpr uint32_t START = 0xFF89CBB0u, P2 = 0xFF89CC40u, P1 = 0xFF89CC70u, LP = 0xFF89CCA0u, ID = 0xFF89CCC0u,
                   MOVE = 0xFF89CD00u, END = 0xFF89CD60u, WAKE = 0xFF89CDA0u, EXIT = 0xFF89CDC0u;
}
Probe p_pub("move_pu_bars_on: a tick");
bool pu_bars_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace pub;
    switch (at) {
    case START: break;
    case P1: goto p1;
    case LP: goto lp;
    case ID: goto id;
    case MOVE: goto move;
    case END: goto end;
    case WAKE: goto wake;
    case EXIT: goto exit;
    default: return false;
    }
    LEAF_BLK(START, 6);
    for (int r : {A8, A9, A10, A11}) {
        c->r[A12] -= 32;
        gsp_wr(c, c->r[A12], 32, c->r[r]);
    }
    c->r[A11] = mov(c, 0x7D);                                       // PU_LEND_X
    c->r[A9] = mov(c, 0xE10);                                       // LPUBAROID
    c->r[A10] = 25;                                                 // movk PU_BAR_VELOCITY
    c->r[A8] = mov(c, c->r[A8]);
    if (!c->z) {
        LEAF_BLK(P2, 2);
        c->r[A9] = mov(c, 0xE11);                                   // RPUBAROID
        c->r[A10] = gsp_sub(c, 0, c->r[A10], 0);
    }
    for (;;) {
    p1:
        hit(p_pub);
        LEAF_BLK(P1, 1);
        c->r[A14] = mov(c, 0x01000060u);                            // OBJLST
        for (;;) {
        lp:
            LEAF_BLK(LP, 2);
            c->r[A14] = mov_ld(c, c->r[A14], 1);
            if (c->z) break;
        id:
            LEAF_BLK(ID, 3);
            c->r[A1] = mov_ld(c, c->r[A14] + 0x190, 0);             // OID
            gsp_sub(c, c->r[A1], c->r[A9], 0);
            if (!c->z) continue;
        move:
            LEAF_BLK(MOVE, 4);
            c->r[A1] = mov_ld(c, c->r[A14] + 0x90, 0);              // OXPOS
            c->r[A1] = gsp_add(c, c->r[A1], c->r[A10], 0);
            gsp_st(c, c->r[A14] + 0x90, 0, c->r[A1]);
        }
    end:
        LEAF_BLK(END, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 2);
        c->r[A11] = gsp_sub(c, c->r[A11], 25, 0);
        if (c->z) break;
    }
exit:
    LEAF_BLK(EXIT, 3);
    for (int r : {A11, A10, A9, A8}) {
        c->r[r] = gsp_rd(c, c->r[A12], 32);
        c->r[A12] += 32;
    }
    {
        const uint32_t t = gsp_rd(c, c->r[A12], 32);                // RETP
        c->r[A12] += 32;
        c->r[A7] = 0xFF89CE10u;
        c->pc = t;
    }
    return false;
}
template <uint32_t A>
bool pu_bars_entry(gsp_t *c, Blocks &blk) { return pu_bars_at(c, blk, A); }

// AWARD.ASM "pin him" message (a9 = its two objects, a0 = the step): #zin slides both in a tick at a time until the
// first is at x a10 (then the flashing and the wait: the original); #zout slides them out until x is off -107..500,
// then deletes them and dies.
namespace pin {
constexpr uint32_t ZIN = 0xFF898670u, ZIN_MOVE = 0xFF8986C0u, ZIN_WAKE = 0xFF8987B0u, ZIN_DONE = 0xFF8987D0u,
                   ZOUT = 0xFF898910u, ZOUT_HI = 0xFF898970u, ZOUT_MOVE = 0xFF8989A0u, ZOUT_WAKE = 0xFF898A90u,
                   ZOUT_DONE = 0xFF898AB0u, ZOUT_DEL2 = 0xFF898AF0u, DIE = 0xFF898B40u, DELOBJ_A = 0xFF803660u,
                   OXPOS = 0x90;
}
Probe p_pin("pin him message: a tick");
// Both objects' x += d (word), a0 to the a12 stack, SLEEPK 1 -> wake.
bool pin_step(gsp_t *c, int32_t sign, uint32_t wake)
{
    c->r[A11] = sign > 0 ? gsp_add(c, c->r[A11], c->r[A0], 0) : gsp_sub(c, c->r[A11], c->r[A0], 0);
    gsp_st(c, c->r[A8] + pin::OXPOS, 0, c->r[A11]);
    c->r[A8] = mov_ld(c, c->r[A9] + 0x20, 1);
    c->r[A11] = mov_ld(c, c->r[A8] + pin::OXPOS, 0);
    c->r[A11] = sign > 0 ? gsp_add(c, c->r[A11], c->r[A0], 0) : gsp_sub(c, c->r[A11], c->r[A0], 0);
    gsp_st(c, c->r[A8] + pin::OXPOS, 0, c->r[A11]);
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, c->r[A0]);
    c->r[A0] = 1;                                                   // SLEEPK 1
    call_original(c, PRCSLP_A, wake);
    return false;
}
bool pin_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace pin;
    switch (at) {
    case ZIN: goto zin;
    case ZIN_MOVE: goto zin_move;
    case ZIN_WAKE: goto zin_wake;
    case ZOUT: goto zout;
    case ZOUT_HI: goto zout_hi;
    case ZOUT_MOVE: goto zout_move;
    case ZOUT_WAKE: goto zout_wake;
    case ZOUT_DONE: goto zout_done;
    case ZOUT_DEL2: goto zout_del2;
    case DIE: goto die;
    default: return false;
    }
zin_wake:
    LEAF_BLK(ZIN_WAKE, 2);
    c->r[A0] = mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
zin:
    hit(p_pin);
    LEAF_BLK(ZIN, 4);
    c->r[A8] = mov_ld(c, c->r[A9], 1);
    c->r[A11] = mov_ld(c, c->r[A8] + OXPOS, 0);
    gsp_sub(c, c->r[A11], c->r[A10], 0);
    if (c->z) {
        continue_original(c, ZIN_DONE);
        return false;
    }
zin_move:
    LEAF_BLK(ZIN_MOVE, 9);
    return pin_step(c, 1, ZIN_WAKE);
zout_wake:
    LEAF_BLK(ZOUT_WAKE, 2);
    c->r[A0] = mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
zout:
    hit(p_pin);
    LEAF_BLK(ZOUT, 4);
    c->r[A8] = mov_ld(c, c->r[A9], 1);
    c->r[A11] = mov_ld(c, c->r[A8] + OXPOS, 0);
    gsp_sub(c, c->r[A11], 0xFFFFFF95u, 0);                          // -107
    if (is_lt(c)) goto zout_done;
zout_hi:
    LEAF_BLK(ZOUT_HI, 2);
    gsp_sub(c, c->r[A11], 500, 0);
    if (is_gt(c)) goto zout_done;
zout_move:
    LEAF_BLK(ZOUT_MOVE, 9);
    return pin_step(c, -1, ZOUT_WAKE);
zout_done:
    LEAF_BLK(ZOUT_DONE, 2);
    c->r[A0] = mov_ld(c, c->r[A9], 1);
    call_original(c, DELOBJ_A, ZOUT_DEL2);
    return false;
zout_del2:
    LEAF_BLK(ZOUT_DEL2, 2);
    c->r[A0] = mov_ld(c, c->r[A9] + 0x20, 1);
    call_original(c, DELOBJ_A, DIE);
    return false;
die:
    LEAF_BLK(DIE, 1);
    c->pc = 0xFF8185E0u;                                            // jauc SUCIDE
    return false;
}
template <uint32_t A>
bool pin_entry(gsp_t *c, Blocks &blk) { return pin_at(c, blk, A); }

// ATTRACT.ASM the high score tables' button waits (WAIT_ON_THOSE_BUTS(_I), MORE_WAITING(_I), laid out alike): SLEEP
// 1 a tick until a button (JUST_WAIT: the original) or the counter (a10 / a8) runs out (on: the original).
template <uint32_t TOP, int REG, uint32_t JUST>
bool attract_wait_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == TOP + 0x50) goto wake;
    if (at == TOP + 0x80) goto r;
    for (;;) {
        LEAF_BLK(TOP, 2);
        c->r[A0] = mov(c, 1);                                       // SLEEP 1
        call_original(c, PRCSLP_A, TOP + 0x50);
        return false;
    wake:
        LEAF_BLK(TOP + 0x50, 1);
        if (!call_leaf(c, TOP + 0x80, get_all_buttons_cur2)) return false;
    r:
        LEAF_BLK(TOP + 0x80, 1);
        if (!c->z) {
            continue_original(c, JUST);
            return false;
        }
        LEAF_BLK(TOP + 0x90, 1);
        if (--c->r[REG] == 0) break;                                // dsjs
    }
    continue_original(c, TOP + 0xA0);
    return false;
}
template <uint32_t TOP, int REG, uint32_t JUST, uint32_t AT>
bool attract_wait_entry(gsp_t *c, Blocks &blk) { return attract_wait_at<TOP, REG, JUST>(c, blk, AT); }
#define ATTRACT_WAIT(T, R, J)                                                                                        \
    {T, leaf_entry<attract_wait_entry<T, R, J, T>>}, {T + 0x50, leaf_entry<attract_wait_entry<T, R, J, T + 0x50>>},   \
        {T + 0x80, leaf_entry<attract_wait_entry<T, R, J, T + 0x80>>}

// ATTRACT.ASM WAIT_110: spin until the word at b1 is not negative (the DCS logo's explosion waits for it).
constexpr uint32_t WAIT_110 = 0xFF8D9FC0u;
bool wait_110(gsp_t *c, Blocks &blk)
{
    for (;;) {
        LEAF_BLK(WAIT_110, 2);
        c->r[18] = mov_ld(c, c->r[17], 1);                          // move *b1,b2,L
        if (!c->n) break;
    }
    continue_original(c, 0xFF8D9FE0u);
    return false;
}

// AWARD.ASM show_options' #wait_die: SLEEPK 1 until show_options_die, then SUCIDE.
constexpr uint32_t WD = 0xFF89D520u, WD_WAKE = 0xFF89D560u, SHOW_OPTIONS_DIE = 0x0110D5B0u;
bool wait_die_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == WD_WAKE) goto wake;
    for (;;) {
        LEAF_BLK(WD, 2);
        c->r[A0] = 1;
        call_original(c, PRCSLP_A, WD_WAKE);
        return false;
    wake:
        LEAF_BLK(WD_WAKE, 2);
        c->r[A14] = mov_ld(c, SHOW_OPTIONS_DIE, 0);
        if (!c->z) break;
    }
    LEAF_BLK(0xFF89D5A0u, 1);                                       // #spo_die
    c->pc = 0xFF8185E0u;                                            // jauc SUCIDE
    return false;
}
template <uint32_t A>
bool wait_die_entry(gsp_t *c, Blocks &blk) { return wait_die_at(c, blk, A); }

}  // namespace

bool register_idle_loops(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"ANNOUNCE_VOICE", ANNOUNCE_VOICE}, {"NOTHING_TO_DO_NOW", AV_NOTHING}, {"NEXT_ANN_QUEUE", NEXT_ANN_QUEUE},
        {"CURRENT_ANN_QUEUE", CURRENT_ANN_QUEUE}, {"SHIFT_BARS_IN_Z_MOTION", SHIFT_BARS}, {"YES_WE_DID", SB_DONE},
        {"ZFLIP_POS_VAR", ZFLIP_POS_VAR}, {"LAST_FLIP", LAST_FLIP}, {"PRCLSP", PRCLSP_A},
        {"get_all_buttons_cur2", GABC2}, {"get_all_buttons_cur", GABC}, {"get_all_sticks_cur", GASC}, {"wait_on_butn", WOB}, {"show_options_die", SHOW_OPTIONS_DIE}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("not laid out as expected (idle loops): ") + name;
            return false;
        }
    if (sym("special_ani") != SPECIAL_ANI || sym("impact_proc") != 0xFF85C260u) {
        error = "SPECIAL.ASM is not laid out as expected (special_ani / impact_proc)";
        return false;
    }
    if (!register_leaves(sym, error, {{"ANNOUNCE_VOICE", ANNOUNCE_VOICE, leaf_entry<announce_voice>},
                                      {"SHIFT_BARS_IN_Z_MOTION", SHIFT_BARS, leaf_entry<shift_bars>},
                                      {"special_ani", SPECIAL_ANI, leaf_entry<special_ani_entry>},
                                      {"any_opp_outside", ANY_OPP_OUTSIDE, leaf_entry<any_opp_outside>},
                                      {"ck_climb_out_side", CK_CLIMB_OUT_SIDE,
                                       leaf_entry<ccos_entry<CK_CLIMB_OUT_SIDE>>}}))
        return false;
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{0xFF835DC0u, leaf_entry<ccos_entry<0xFF835DC0u>>},
                                   {MDF_TOP, leaf_entry<mdf_entry<MDF_TOP>>},
                                   {AV_SOMETHING, leaf_entry<announce_voice_entry<AV_SOMETHING>>},
                                   {av::NRQ2, leaf_entry<announce_voice_entry<av::NRQ2>>},
                                   {av::R_FAKE, leaf_entry<announce_voice_entry<av::R_FAKE>>},
                                   {av::R_ANN, leaf_entry<announce_voice_entry<av::R_ANN>>},
                                   {av::WAKE, leaf_entry<announce_voice_entry<av::WAKE>>},
                                   {av::R_FAKE2, leaf_entry<announce_voice_entry<av::R_FAKE2>>},
                                   {av::R_TRIPLE, leaf_entry<announce_voice_entry<av::R_TRIPLE>>},
                                   {av::WAKE2, leaf_entry<announce_voice_entry<av::WAKE2>>},
                                   {AV_NOTHING, leaf_entry<announce_voice_entry<AV_NOTHING>>},
                                   {GABC2, leaf_entry<get_all_buttons_cur2>},
                                   {GABC, leaf_entry<get_all_cur<GABC, get_but_val_cur>>},
                                   {GASC, leaf_entry<get_all_cur<GASC, get_stick_val_cur>>},
                                   {GABC2_R1, leaf_entry<gabc2_entry<GABC2_R1>>},
                                   {GABC2_R2, leaf_entry<gabc2_entry<GABC2_R2>>},
                                   {WOB, leaf_entry<wob_entry<WOB>>},
                                   {WOB_WAKE, leaf_entry<wob_entry<WOB_WAKE>>},
                                   {WOB_R, leaf_entry<wob_entry<WOB_R>>},
                                   {WOB_NOBUTN, leaf_entry<wob_entry<WOB_NOBUTN>>},
                                   {WOB_EXIT, leaf_entry<wob_entry<WOB_EXIT>>},
                                   {WD, leaf_entry<wait_die_entry<WD>>},
                                   ATTRACT_WAIT(0xFF8CFF60u, A10, 0xFF8D03F0u),
                                   ATTRACT_WAIT(0xFF8D02F0u, A8, 0xFF8D03F0u),
                                   ATTRACT_WAIT(0xFF8D08C0u, A10, 0xFF8D0D50u),
                                   ATTRACT_WAIT(0xFF8D0C50u, A8, 0xFF8D0D50u),
                                   {WAIT_110, leaf_entry<wait_110>},
                                   {pin::ZIN, leaf_entry<pin_entry<pin::ZIN>>},
                                   {shd::START, leaf_entry<shadow_entry<shd::START>>},
                                   {pub::START, leaf_entry<pu_bars_entry<pub::START>>},
                                   {pub::P1, leaf_entry<pu_bars_entry<pub::P1>>},
                                   {pub::LP, leaf_entry<pu_bars_entry<pub::LP>>},
                                   {pub::ID, leaf_entry<pu_bars_entry<pub::ID>>},
                                   {pub::MOVE, leaf_entry<pu_bars_entry<pub::MOVE>>},
                                   {pub::END, leaf_entry<pu_bars_entry<pub::END>>},
                                   {pub::WAKE, leaf_entry<pu_bars_entry<pub::WAKE>>},
                                   {pub::EXIT, leaf_entry<pu_bars_entry<pub::EXIT>>},
                                   {shd::W1, leaf_entry<shadow_entry<shd::W1>>},
                                   {shd::R_OBJ, leaf_entry<shadow_entry<shd::R_OBJ>>},
                                   {shd::W2, leaf_entry<shadow_entry<shd::W2>>},
                                   {shd::END, leaf_entry<shadow_entry<shd::END>>},
                                   {CK_TOP.start, leaf_entry<ck_out_entry<true, false>>},
                                   {CK_TOP.ret, leaf_entry<ck_out_entry<true, true>>},
                                   {CK_BOT.start, leaf_entry<ck_out_entry<false, false>>},
                                   {CK_BOT.ret, leaf_entry<ck_out_entry<false, true>>},
                                   {pin::ZIN_MOVE, leaf_entry<pin_entry<pin::ZIN_MOVE>>},
                                   {pin::ZIN_WAKE, leaf_entry<pin_entry<pin::ZIN_WAKE>>},
                                   {pin::ZOUT, leaf_entry<pin_entry<pin::ZOUT>>},
                                   {pin::ZOUT_HI, leaf_entry<pin_entry<pin::ZOUT_HI>>},
                                   {pin::ZOUT_MOVE, leaf_entry<pin_entry<pin::ZOUT_MOVE>>},
                                   {pin::ZOUT_WAKE, leaf_entry<pin_entry<pin::ZOUT_WAKE>>},
                                   {pin::ZOUT_DONE, leaf_entry<pin_entry<pin::ZOUT_DONE>>},
                                   {pin::ZOUT_DEL2, leaf_entry<pin_entry<pin::ZOUT_DEL2>>},
                                   {pin::DIE, leaf_entry<pin_entry<pin::DIE>>},
                                   {WD_WAKE, leaf_entry<wait_die_entry<WD_WAKE>>},
                                   {MDF_WAKE, leaf_entry<mdf_entry<MDF_WAKE>>},
                                   {SA_DIE + 0x30, leaf_entry<sa_die_rest>},
                                   {IP2_LOOP, leaf_entry<impact_entry<IP2_LOOP>>},
                                   {IMPACT_PROC2, leaf_entry<impact_start<true>>},
                                   {IMPACT_PROC, leaf_entry<impact_start<false>>},
                                   {BEGIN_ANI, leaf_entry<begin_ani>},
                                   {BA_R_BEGIN, leaf_entry<begin_ani_after>},
                                   {IP2_WAKE, leaf_entry<impact_entry<IP2_WAKE>>},
                                   {IP2_BACK, leaf_entry<impact_entry<IP2_BACK>>},
                                   {IP_LOOP, leaf_entry<impact_entry<IP_LOOP>>},
                                   {IP_WAKE, leaf_entry<impact_entry<IP_WAKE>>},
                                   {IP_BACK, leaf_entry<impact_entry<IP_BACK>>}})
        if (!gsp_native_register(addr, 1, fn, "impact_proc(2) (the loop, a wake, or back from special_ani)")) {
            error = "cannot register native impact_proc loops";
            return false;
        }
    return true;
}

}  // namespace wwf::native

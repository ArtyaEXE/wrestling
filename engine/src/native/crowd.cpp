// CROWD.ASM: the crowd process and animate_back.
//  - crowd_anim's main loop: sleep a tick (PRCSLP: the scheduler, the original's; longer while reduce_bog), then for
//    each CROWDDATA entry with a script animate_back; every other tick (#cd_done) the background list's crowd
//    objects (low z) take their entry's current frame: image, size, SAG, z-compression bits, and the position moved by
//    the change of animation point (and of width when flipped);
//  - animate_back: a4 = entry: count its TIME down; at 0 the script's next frame (TIME, FRAME), or a command: goto,
//    random wait, end (-1), random repeat count, repeat while the count lasts; code (`call a0`: the original's).
#include "native/native.h"

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t MAIN_LOOP = 0xFFCD3CA0u, AFTER_SLEEP = 0xFFCD3D50u, CD_LOOP = 0xFFCD3D80u, CD_DONE = 0xFFCD43C0u,
                   ANIMATE_BACK = 0xFFCD3E00u, CANI = 0xFFCD3F60u, CANI_TABLE = 0xFFCD3FF0u, PRCSLP = 0xFF818480u;
constexpr uint32_t C_CODE = 0xFFCD40B0u, C_END = 0xFFCD4120u, C_GOTO = 0xFFCD4150u, C_RNDWAIT = 0xFFCD4190u,
                   C_RANDOM_REPEAT = 0xFFCD4220u, C_SHOULD_REPEAT = 0xFFCD42B0u;
constexpr uint32_t SCPTR = 0x00, TIME = 0x20, FRAME = 0x30, REPEAT_P = 0x90, REPEAT_N = 0xB0, BSIZE = 0xC0;
constexpr uint32_t REDUCE_BOG = 0x010F43F0u, CROWDDATA = 0x011B8110u, BAKLST = 0x010000A0u, PCNT = 0x010F22A0u,
                   HICROWDZ = 0x1D;
constexpr uint32_t OXVEL = 0x20, OYVEL = 0x40, OXPOS = 0x90, OYPOS = 0xB0, OZPOS = 0xD0, OCTRL = 0xF0, OSAG = 0x110,
                   OSIZE = 0x130, OIMG = 0x170, ISIZEX = 0x00, IANIOFFX = 0x20, IANIOFFY = 0x30, ISAG = 0x40,
                   ICTRL = 0x60;
constexpr int B_FLIPH = 4;

Probe p_ab("animate_back: tick"), p_ab_next("animate_back: next frame"), p_ab_code("animate_back: code (original)");
Probe p_ab_end("animate_back: end"), p_ab_goto("animate_back: goto"), p_ab_wait("animate_back: random wait"),
    p_ab_rrep("animate_back: random repeat count"), p_ab_rep("animate_back: repeat"),
    p_ab_rep_last("animate_back: repeats over"), p_ab_other("animate_back: other command (original)");
Probe p_cd("crowd: an entry"), p_cd_bog("crowd: reduce_bog: long sleep"), p_cd_odd("crowd: odd tick: background frames"),
    p_cd_obj("crowd: a background object takes its frame"), p_cd_flip("crowd: flipped object");

}  // namespace

bool animate_back(gsp_t *c, Blocks &blk)
{
    hit(p_ab);
    LEAF_BLK(ANIMATE_BACK, 3);
    c->r[A14] = mov_ld(c, c->r[A4] + TIME, 0);
    c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);                        // dec
    if (!c->z) {
        LEAF_BLK(0xFFCD3E40u, 3);
        gsp_st(c, c->r[A4] + TIME, 0, c->r[A14]);
        c->r[A14] = 1;                                              // movk (Z from the dec: clear)
        leaf_rets(c);
        return true;
    }
next_command:
    LEAF_BLK(0xFFCD3E80u, 1);                                       // #next_command
    c->r[A5] = mov_ld(c, c->r[A4] + SCPTR, 1);
    for (;;) {
        LEAF_BLK(0xFFCD3EA0u, 2);                                   // #next_in_the_QUEUE
        c->r[A14] = mov_ld(c, c->r[A5], 0);
        c->r[A5] += c->fs[0];
        if (!c->n) {
            hit(p_ab_next);
            LEAF_BLK(0xFFCD3EC0u, 7);
            gsp_st(c, c->r[A4] + TIME, 0, c->r[A14]);
            c->r[A14] = mov_ld(c, c->r[A5], 1);
            c->r[A5] += c->fs[1];
            gsp_st(c, c->r[A4] + FRAME, 1, c->r[A14]);
            gsp_st(c, c->r[A4] + SCPTR, 1, c->r[A5]);
            c->r[A14] = 1;                                          // movk 1 / dec: Z set
            c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
            leaf_rets(c);
            return true;
        }
        LEAF_BLK(CANI, 5);                                          // #cani_command
        c->r[A14] &= 0x7FFF;
        c->z = c->r[A14] == 0;
        c->r[A14] = gsp_sll(c, c->r[A14], 5);
        c->r[A14] = gsp_add(c, c->r[A14], CANI_TABLE, 0);
        c->r[A14] = mov_ld(c, c->r[A14], 1);                        // jump a14
        switch (c->r[A14]) {
        case C_END:
            hit(p_ab_end);
            LEAF_BLK(C_END, 2);
            c->r[A14] = mov(c, 0xFFFFFFFFu);
            leaf_rets(c);
            return true;
        case C_GOTO: {
            hit(p_ab_goto);
            LEAF_BLK(C_GOTO, 3);
            const uint32_t t = mov_ld(c, c->r[A5], 1);              // move *a5+,a5,L
            c->r[A5] = t;
            gsp_st(c, c->r[A4] + SCPTR, 1, c->r[A5]);
            goto next_command;
        }
        case C_RNDWAIT:
            hit(p_ab_wait);
            LEAF_BLK(C_RNDWAIT, 2);
            c->r[A0] = mov_ld(c, c->r[A5], 0);
            c->r[A5] += c->fs[0];
            if (!call_leaf(c, 0xFFCD41D0u, rndrng0)) return false;
            LEAF_BLK(0xFFCD41D0u, 3);
            gsp_st(c, c->r[A4] + TIME, 0, c->r[A0]);
            gsp_st(c, c->r[A4] + SCPTR, 1, c->r[A5]);
            leaf_rets(c);
            return true;
        case C_RANDOM_REPEAT:
            hit(p_ab_rrep);
            LEAF_BLK(C_RANDOM_REPEAT, 3);
            c->r[A0] = mov_ld(c, c->r[A5], 0);
            c->r[A5] += c->fs[0];
            gsp_st(c, c->r[A4] + REPEAT_P, 1, c->r[A5]);
            if (!call_leaf(c, 0xFFCD4280u, rndrng0)) return false;
            LEAF_BLK(0xFFCD4280u, 2);
            gsp_st(c, c->r[A4] + REPEAT_N, 0, c->r[A0]);
            continue;
        case C_SHOULD_REPEAT:
            LEAF_BLK(C_SHOULD_REPEAT, 4);
            c->r[A0] = mov_ld(c, c->r[A4] + REPEAT_N, 0);
            c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
            gsp_st(c, c->r[A4] + REPEAT_N, 0, c->r[A0]);
            if (!c->z) {
                LEAF_BLK(0xFFCD4310u, 1);
                if (!c->n) {
                    hit(p_ab_rep);
                    LEAF_BLK(0xFFCD4320u, 3);
                    gsp_st(c, c->r[A4] + SCPTR, 1, gsp_ld(c, c->r[A4] + REPEAT_P, 1));
                    c->r[A5] = mov_ld(c, c->r[A4] + REPEAT_P, 1);
                    continue;
                }
            }
            hit(p_ab_rep_last);
            LEAF_BLK(0xFFCD4380u, 3);                               // REACHED_LAST_LOOP
            c->r[A0] = 0;
            c->z = 1;
            gsp_st(c, c->r[A4] + REPEAT_N, 0, c->r[A0]);
            continue;
        case C_CODE:
            hit(p_ab_code);
            c->pc = C_CODE;                                         // a routine from the script (`call a0`)
            return false;
        default:
            hit(p_ab_other);
            c->pc = c->r[A14];
            return false;
        }
    }
}

namespace {

enum class At { MainLoop, AfterSleep, CdLoop };

// The crowd process from `at` (its loop never returns: it sleeps in PRCSLP, the original's).
bool crowd_main(gsp_t *c, Blocks &blk, At at)
{
    switch (at) {
    case At::MainLoop: break;
    case At::AfterSleep: goto after_sleep;
    case At::CdLoop: goto cd_loop;
    }
    for (;;) {
        LEAF_BLK(MAIN_LOOP, 3);                                     // #main_loop
        c->r[A0] = 1;                                               // movk
        c->r[A14] = mov_ld(c, REDUCE_BOG, 0);
        if (!c->z) {
            hit(p_cd_bog);
            LEAF_BLK(0xFFCD3CF0u, 1);
            c->r[A0] = mov(c, 0x7FFF);
        }
        LEAF_BLK(0xFFCD3D10u, 2);                                   // #slp: SLEEPR a0
        c->r[A0] = mov(c, c->r[A0]);
        call_original(c, PRCSLP, AFTER_SLEEP);
        return false;
    after_sleep:
        LEAF_BLK(AFTER_SLEEP, 1);
        c->r[A4] = mov(c, CROWDDATA - BSIZE);
        for (;;) {
        cd_loop:
            LEAF_BLK(CD_LOOP, 3);                                   // #cd_loop
            c->r[A4] = gsp_add(c, c->r[A4], BSIZE, 0);
            c->r[A14] = mov_ld(c, c->r[A4] + SCPTR, 1);
            if (c->z) break;
            hit(p_cd);
            LEAF_BLK(0xFFCD3DD0u, 1);
            if (!call_leaf(c, 0xFFCD3DF0u, animate_back)) return false;  // its return jumps back to #cd_loop
            LEAF_BLK(0xFFCD3DF0u, 1);                               // jruc #cd_loop
        }
        LEAF_BLK(CD_DONE, 3);                                       // #cd_done
        c->r[A14] = mov_ld(c, PCNT, 0);
        c->z = !(c->r[A14] & 1);
        if (c->z) continue;                                         // even tick: #main_loop
        hit(p_cd_odd);
        LEAF_BLK(0xFFCD4410u, 1);
        c->r[A8] = mov_ld(c, BAKLST, 1);
        for (;;) {
            LEAF_BLK(0xFFCD4440u, 3);                               // #bakloop
            c->r[A0] = mov_ld(c, c->r[A8] + OZPOS, 0);
            c->r[A0] = gsp_srl(c, c->r[A0], 1);
            if (!c->c) {
                LEAF_BLK(0xFFCD4480u, 2);
                gsp_sub(c, c->r[A0], HICROWDZ, 0);
                if (!is_gt(c)) {
                    LEAF_BLK(0xFFCD44B0u, 9);
                    c->r[A1] = mov(c, c->r[A0]);
                    c->r[A1] = gsp_sll(c, c->r[A1], 6);
                    c->r[A0] = gsp_sll(c, c->r[A0], 7);
                    c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);   // x 192 (BSIZE)
                    c->r[A0] = gsp_add(c, c->r[A0], CROWDDATA, 0);
                    c->r[A0] = mov_ld(c, c->r[A0] + FRAME, 1);
                    c->r[A1] = mov_ld(c, c->r[A8] + OIMG, 1);
                    gsp_sub(c, c->r[A1], c->r[A0], 0);
                    if (!c->z) {
                        hit(p_cd_obj);
                        LEAF_BLK(0xFFCD4580u, 7);
                        c->r[A1] = mov_ld(c, c->r[A8] + OCTRL, 0);
                        c->r[A2] = mov_ld(c, c->r[A8] + OXPOS, 0);
                        c->r[A3] = mov_ld(c, c->r[A8] + OXVEL, 0);
                        c->r[A4] = mov_ld(c, c->r[A0] + IANIOFFX, 0);
                        c->r[A5] = 0;
                        c->z = 1;
                        c->z = !((c->r[A1] >> B_FLIPH) & 1);
                        if (!c->z) {                                // flipped: mirrored point, width change
                            hit(p_cd_flip);
                            LEAF_BLK(0xFFCD4630u, 4);
                            c->r[A4] = gsp_sub(c, 0, c->r[A4], 0);
                            c->r[A5] = mov_ld(c, c->r[A8] + OSIZE, 0);   // OSIZEX
                            c->r[A14] = mov_ld(c, c->r[A0] + ISIZEX, 0);
                            c->r[A5] = gsp_sub(c, c->r[A5], c->r[A14], 0);
                        }
                        LEAF_BLK(0xFFCD4690u, 20);                  // #noflip
                        c->r[A2] = gsp_add(c, c->r[A2], c->r[A3], 0);
                        c->r[A2] = gsp_sub(c, c->r[A2], c->r[A4], 0);
                        c->r[A2] = gsp_add(c, c->r[A2], c->r[A5], 0);
                        gsp_st(c, c->r[A8] + OXPOS, 0, c->r[A2]);
                        gsp_st(c, c->r[A8] + OXVEL, 0, c->r[A4]);
                        c->r[A2] = mov_ld(c, c->r[A8] + OYPOS, 0);
                        c->r[A3] = mov_ld(c, c->r[A8] + OYVEL, 0);
                        c->r[A4] = mov_ld(c, c->r[A0] + IANIOFFY, 0);
                        c->r[A2] = gsp_add(c, c->r[A2], c->r[A3], 0);
                        c->r[A2] = gsp_sub(c, c->r[A2], c->r[A4], 0);
                        gsp_st(c, c->r[A8] + OYPOS, 0, c->r[A2]);
                        gsp_st(c, c->r[A8] + OYVEL, 0, c->r[A4]);
                        c->r[A2] = mov(c, c->r[A0]);
                        c->r[A3] = mov(c, c->r[A1]);
                        gsp_st(c, c->r[A8] + OIMG, 1, c->r[A2]);
                        gsp_st(c, c->r[A8] + OSIZE, 1, gsp_ld(c, c->r[A2], 1));
                        gsp_st(c, c->r[A8] + OSAG, 1, gsp_ld(c, c->r[A2] + ISAG, 1));
                        c->fs[0] = 5;                               // setf 5,0,0: the 5 z compression bits
                        c->fe[0] = 0;
                        gsp_st(c, c->r[A8] + OCTRL + 7, 0, gsp_ld(c, c->r[A2] + ICTRL + 7, 0));
                        c->fs[0] = 16;                              // setf 16,1,0
                        c->fe[0] = 1;
                    }
                }
            }
            LEAF_BLK(0xFFCD48B0u, 2);                               // #bakskip
            c->r[A8] = mov_ld(c, c->r[A8], 1);
            if (c->z) break;
        }
        LEAF_BLK(0xFFCD48D0u, 1);                                   // jruc #main_loop
    }
}

template <At A>
bool crowd_entry(gsp_t *c, Blocks &blk)
{
    return crowd_main(c, blk, A);
}

}  // namespace

bool register_crowd(const SymbolLookup &sym, std::string &error)
{
    if (sym("__blk5#cd_loop") != CD_LOOP || sym("__blk5#cd_done") != CD_DONE || sym("__blk5#cani_command") != CANI ||
        sym("__blk5#main_loop") != MAIN_LOOP || sym("__blk5#_goto") != C_GOTO || sym("__blk5#_CODE") != C_CODE ||
        sym("__blk5#cani_commands") != CANI_TABLE || sym("PRCSLP") != PRCSLP || sym("CROWDDATA") != CROWDDATA ||
        sym("reduce_bog") != REDUCE_BOG || sym("BAKLST") != BAKLST || sym("PCNT") != PCNT) {
        error = "CROWD.ASM is not laid out as expected (crowd_anim's loop)";
        return false;
    }
    if (!register_leaves(sym, error, {{"animate_back", ANIMATE_BACK, leaf_entry<animate_back>},
                                      {"__blk5#cd_loop", CD_LOOP, leaf_entry<crowd_entry<At::CdLoop>>},
                                      {"__blk5#main_loop", MAIN_LOOP, leaf_entry<crowd_entry<At::MainLoop>>}}))
        return false;
    if (!gsp_native_register(AFTER_SLEEP, 1, leaf_entry<crowd_entry<At::AfterSleep>>, "crowd@after PRCSLP")) {
        error = "cannot register native crowd@after PRCSLP";
        return false;
    }
    return true;
}

}  // namespace wwf::native

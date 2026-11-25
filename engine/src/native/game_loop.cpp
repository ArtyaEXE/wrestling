// WRESTLE.ASM: the game process's match loop (after DONT_OPEN_ANYTHING, `#loop` each tick):
//  check_collisions, final_confine (wrestlers holding someone: set_collision_boxes + confine_wrestler again),
//  set_images, BGND_UD1 every eighth tick (not while the audit display is up), SLEEPK 1, read_switches, then -
//  unless the match is over (postgame_audits: the original's) - scroll_world, round_tickcount, and the time out
//  (the original's). Every call goes through the dispatcher (most of them are native there), with a native
//  continuation at its return.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t LOOP = 0xFF825650u, R_COLL = 0xFF825680u, R_FINAL = 0xFF8256A0u, R_IMAGES = 0xFF8256D0u,
                   R_BGND = 0xFF825790u, R_SLEEP = 0xFF825810u, R_SWITCHES = 0xFF825840u, MATCH_OVER_BLK = 0xFF825880u,
                   R_SCROLL = 0xFF825910u, TIME_OUT_BLK = 0xFF8259C0u;
constexpr uint32_t FINAL_CONFINE = 0xFF833F10u, FC_R_SCB = 0xFF834010u, FC_R_CONF = 0xFF834040u;
constexpr uint32_t CHECK_COLLISIONS = 0xFFCC97A0u, SET_IMAGES = 0xFF856420u, BGND_UD1 = 0xFF819F80u,
                   PRCSLP_A = 0xFF818480u, READ_SWITCHES = 0xFF83DB60u, SCROLL_WORLD = 0xFF8399B0u,
                   SET_COLLISION_BOXES = 0xFFCC9210u, CONFINE_WRESTLER = 0xFF829870u;
constexpr uint32_t BGND_CNTR = 0x010F4410u, AUDIT_UD_FLAG = 0x01162AE0u, MATCH_OVER = 0x010F4280u,
                   ROUND_TICKCOUNT = 0x010F3140u, MATCH_TIME = 0x010F4250u, PROCESS_PTRS = 0x010F2A60u;
constexpr uint32_t ATTACH_PROC = 0x3E0, NUM_WRES = 7;

Probe p_gl("game loop: tick"), p_gl_bg("game loop: BGND_UD1"), p_gl_audit("game loop: BGND_UD1 put off (audit)"),
    p_gl_over("game loop: match over (the original)"), p_gl_timeout("game loop: time out (the original)");
Probe p_fc_att("final_confine: attached: confined again");

// final_confine from its entry or a return into it.
bool final_confine_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case FINAL_CONFINE: break;
    case FC_R_SCB:
        LEAF_BLK(FC_R_SCB, 1);
        call_original(c, CONFINE_WRESTLER, FC_R_CONF);              // calla confine_wrestler
        return false;
    case FC_R_CONF: goto r_conf;
    default: return false;
    }
    LEAF_BLK(FINAL_CONFINE, 3);
    c->r[A1] = mov(c, NUM_WRES);
    c->r[A2] = mov(c, PROCESS_PTRS);
    push_l(c, c->r[A13]);
    for (;;) {
        LEAF_BLK(0xFF833F70u, 2);                                   // #loop
        c->r[A13] = mov_ld(c, c->r[A2], 1);
        c->r[A2] += c->fs[1];
        if (!c->z) {
            LEAF_BLK(0xFF833F90u, 2);
            c->r[A0] = mov_ld(c, c->r[A13] + ATTACH_PROC, 1);
            if (!c->z) {
                hit(p_fc_att);
                LEAF_BLK(0xFF833FC0u, 3);
                push_l(c, c->r[A1]);
                push_l(c, c->r[A2]);
                call_original(c, SET_COLLISION_BOXES, FC_R_SCB);    // calla set_collision_boxes
                return false;
            r_conf:
                LEAF_BLK(FC_R_CONF, 2);
                c->r[A2] = pop_l(c);
                c->r[A1] = pop_l(c);
            }
        }
        LEAF_BLK(0xFF834060u, 1);                                   // #inactive / #no_attach: dsj
        if (--c->r[A1] == 0) break;
    }
    LEAF_BLK(0xFF834070u, 2);
    c->r[A13] = pop_l(c);
    leaf_rets(c);
    return true;
}

bool game_loop_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case LOOP: break;
    case R_COLL: goto r_coll;
    case R_FINAL: goto r_final;
    case R_IMAGES: goto r_images;
    case R_BGND: goto r_bgnd;
    case R_SLEEP: goto r_sleep;
    case R_SWITCHES: goto r_switches;
    case R_SCROLL: goto r_scroll;
    default: return false;
    }
loop:
    hit(p_gl);
    LEAF_BLK(LOOP, 1);
    call_original(c, CHECK_COLLISIONS, R_COLL);
    return false;
r_coll:
    LEAF_BLK(R_COLL, 1);
    gsp_push(c, R_FINAL);                                           // callr final_confine
    if (!final_confine_at(c, blk, FINAL_CONFINE)) return false;
r_final:
    LEAF_BLK(R_FINAL, 1);
    call_original(c, SET_IMAGES, R_IMAGES);
    return false;
r_images:
    LEAF_BLK(R_IMAGES, 2);
    c->r[A2] = mov_ld(c, BGND_CNTR, 0);
    if (--c->r[A2] == 0) {                                          // dsjs a2,#no_bg
        LEAF_BLK(0xFF825710u, 3);
        c->r[A2] = gsp_add(c, c->r[A2], 1, 0);
        c->r[A14] = mov_ld(c, AUDIT_UD_FLAG, 0);
        if (!c->z) {
            hit(p_gl_audit);
        } else {
            hit(p_gl_bg);
            LEAF_BLK(0xFF825760u, 1);
            call_original(c, BGND_UD1, R_BGND);
            return false;
        r_bgnd:
            LEAF_BLK(R_BGND, 1);
            c->r[A2] = 8;                                           // movk
        }
    }
    LEAF_BLK(0xFF8257A0u, 3);                                       // #no_bg
    gsp_st(c, BGND_CNTR, 0, c->r[A2]);
    c->r[A0] = 1;                                                   // movk: SLEEPK 1
    call_original(c, PRCSLP_A, R_SLEEP);
    return false;
r_sleep:
    LEAF_BLK(R_SLEEP, 1);
    call_original(c, READ_SWITCHES, R_SWITCHES);
    return false;
r_switches:
    LEAF_BLK(R_SWITCHES, 2);
    c->r[A0] = mov_ld(c, MATCH_OVER, 0);
    if (!c->z) {
        hit(p_gl_over);
        continue_original(c, MATCH_OVER_BLK);
        return false;
    }
    LEAF_BLK(0xFF8258E0u, 1);                                       // #not_over
    call_original(c, SCROLL_WORLD, R_SCROLL);
    return false;
r_scroll:
    LEAF_BLK(R_SCROLL, 5);
    c->r[A0] = mov_ld(c, ROUND_TICKCOUNT, 0);
    c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
    gsp_st(c, ROUND_TICKCOUNT, 0, c->r[A0]);
    c->r[A0] = mov_ld(c, MATCH_TIME, 1);
    if (!c->z) goto loop;
    hit(p_gl_timeout);
    continue_original(c, TIME_OUT_BLK);
    return false;
}

template <uint32_t A>
bool game_loop_entry(gsp_t *c, Blocks &blk)
{
    return game_loop_at(c, blk, A);
}
template <uint32_t A>
bool final_confine_entry(gsp_t *c, Blocks &blk)
{
    return final_confine_at(c, blk, A);
}

}  // namespace

bool register_game_loop(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"__blk363#loop", LOOP}, {"__blk363#not_over", 0xFF8258E0u}, {"final_confine", FINAL_CONFINE},
        {"check_collisions", CHECK_COLLISIONS}, {"set_images", SET_IMAGES}, {"BGND_UD1", BGND_UD1},
        {"PRCSLP", PRCSLP_A}, {"read_switches", READ_SWITCHES}, {"scroll_world", SCROLL_WORLD},
        {"set_collision_boxes", SET_COLLISION_BOXES}, {"confine_wrestler", CONFINE_WRESTLER},
        {"bgnd_cntr", BGND_CNTR}, {"audit_ud_flag", AUDIT_UD_FLAG}, {"match_over", MATCH_OVER},
        {"round_tickcount", ROUND_TICKCOUNT}, {"match_time", MATCH_TIME}, {"process_ptrs", PROCESS_PTRS}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("WRESTLE.ASM (the game loop) is not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {LOOP, leaf_entry<game_loop_entry<LOOP>>},
        {R_COLL, leaf_entry<game_loop_entry<R_COLL>>},
        {R_FINAL, leaf_entry<game_loop_entry<R_FINAL>>},
        {R_IMAGES, leaf_entry<game_loop_entry<R_IMAGES>>},
        {R_BGND, leaf_entry<game_loop_entry<R_BGND>>},
        {R_SLEEP, leaf_entry<game_loop_entry<R_SLEEP>>},
        {R_SWITCHES, leaf_entry<game_loop_entry<R_SWITCHES>>},
        {R_SCROLL, leaf_entry<game_loop_entry<R_SCROLL>>},
        {FINAL_CONFINE, leaf_entry<final_confine_entry<FINAL_CONFINE>>},
        {FC_R_SCB, leaf_entry<final_confine_entry<FC_R_SCB>>},
        {FC_R_CONF, leaf_entry<final_confine_entry<FC_R_CONF>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "the game loop / final_confine (an entry or a return)")) {
            error = "cannot register native game loop entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native

// WRESTLE.ASM: the game process's match loop (after DONT_OPEN_ANYTHING, `#loop` each tick):
//  check_collisions, final_confine (wrestlers holding someone: set_collision_boxes + confine_wrestler again),
//  set_images, BGND_UD1 every eighth tick (not while the audit display is up), SLEEPK 1, read_switches, then -
//  unless the match is over (postgame_audits: the original's) - scroll_world, round_tickcount, and the time out
//  (the original's). The sprite layout and arena background are direct C++ calls.
#include "native/native.h"
#include "game/background.h"
#include "game/wrestler_sprites.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t LOOP = 0xFF825650u, R_COLL = 0xFF825680u,
                   R_SLEEP = 0xFF825810u, R_SWITCHES = 0xFF825840u, MATCH_OVER_BLK = 0xFF825880u,
                   R_SCROLL = 0xFF825910u, TIME_OUT_BLK = 0xFF8259C0u;
constexpr uint32_t CHECK_COLLISIONS = 0xFFCC97A0u,
                   PRCSLP_A = 0xFF818480u, READ_SWITCHES = 0xFF83DB60u, SCROLL_WORLD = 0xFF8399B0u;
constexpr uint32_t BGND_CNTR = 0x010F4410u, AUDIT_UD_FLAG = 0x01162AE0u, MATCH_OVER = 0x010F4280u,
                   ROUND_TICKCOUNT = 0x010F3140u, MATCH_TIME = 0x010F4250u;

Probe p_gl("game loop: tick"), p_gl_bg("game loop: BGND_UD1"), p_gl_audit("game loop: BGND_UD1 put off (audit)"),
    p_gl_over("game loop: match over (the original)"), p_gl_timeout("game loop: time out (the original)");

bool game_loop_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case LOOP: break;
    case R_COLL: goto r_coll;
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
    if (!game::call_cpp<game::confine_attached_wrestlers>(c)) return false;
    if (!game::call_cpp<game::layout_wrestler_sprites>(c)) return false;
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
            if (!game::call_cpp<game::update_main_background>(c)) return false;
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
}  // namespace

bool register_game_loop(const SymbolLookup &sym, std::string &error)
{
    game::bind_background_scene({sym,error});
    game::bind_wrestler_sprites({sym,error});
    game::bind_wrestler_bounds({sym,error});
    if (!error.empty()) return false;
    const std::pair<const char *, uint32_t> syms[] = {
        {"__blk363#loop", LOOP}, {"__blk363#not_over", 0xFF8258E0u},
        {"check_collisions", CHECK_COLLISIONS},
        {"PRCSLP", PRCSLP_A}, {"read_switches", READ_SWITCHES}, {"scroll_world", SCROLL_WORLD},
        {"bgnd_cntr", BGND_CNTR}, {"audit_ud_flag", AUDIT_UD_FLAG}, {"match_over", MATCH_OVER},
        {"round_tickcount", ROUND_TICKCOUNT}, {"match_time", MATCH_TIME}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("WRESTLE.ASM (the game loop) is not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {LOOP, leaf_entry<game_loop_entry<LOOP>>},
        {R_COLL, leaf_entry<game_loop_entry<R_COLL>>},
        {R_SLEEP, leaf_entry<game_loop_entry<R_SLEEP>>},
        {R_SWITCHES, leaf_entry<game_loop_entry<R_SWITCHES>>},
        {R_SCROLL, leaf_entry<game_loop_entry<R_SCROLL>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "the game loop (an entry or a return)")) {
            error = "cannot register native game loop entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native

// TAKER.ASM: the finisher waits for two pins, scrolls to the coffin and starts its shaker.
#include "game/fighter_motion.h"
#include "game/coffin_finish.h"
#include "game/background.h"
#include "game/mproc.h"
#include "game/switch_input.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
struct Addresses {
    uint32_t prcslp, sucide, entry, reset, input[3], after_scroll, camera_wake, settle, completion;
    uint32_t shake, shake_wake, world_x, world_y, raising, active, door, up, inside, victim, complete, pins[2];
} a;
native::Probe pending("coffin: waiting for pins"), refused("coffin: ineligible"), far("coffin: too far"),
    pan("coffin: scrolling"), shake("coffin: shaker"), wait_done("coffin: waiting for completion"), end("coffin: complete");
int restart(gsp_t *c)
{
    arm_input_window(c);
    return sleep(c, a.prcslp, 1, a.reset);
}
int start(gsp_t *c)
{
    c->r[A14] = 0;
    c->z = 1;
    for (auto field : {a.active, a.door, a.up, a.inside}) wr_word(c, field, 0);
    return restart(c);
}
int shake_step(gsp_t *c)
{
    auto &r = c->r;
    for (auto [origin, world] : {std::pair{r[A8], a.world_x}, std::pair{r[A9], a.world_y}}) {
        draw_zero_to(c, 4);
        r[A11] = gsp_sll(c, gsp_sub(c, 2, r[A0], 0), 16);
        r[A10] = gsp_add(c, origin, r[A11], 0);
        wr_long(c, world, r[A10]);
    }
    if (!call_cpp<update_main_background>(c)) return 1;
    native::hit(shake);
    return sleep(c, a.prcslp, 3, a.shake_wake);
}
int shake_start(gsp_t *c)
{
    c->r[A8] = rd_long(c, a.world_x);
    c->r[A9] = rd_long(c, a.world_y);
    return shake_step(c);
}
int finish_scroll(gsp_t *c)
{
    if (!create(c, G::FIREWRK_PID, a.shake)) return 1;
    // adjust_view has one JSRP caller. RETP pops its slot and leaves the
    // instruction after EXGPC (the finisher entry) in A7.
    c->r[A12] += 32;
    c->r[A7] = a.entry;
    return sleep(c, a.prcslp, 15, a.settle);
}
int move_camera(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = gsp_add(c, rd_long(c, a.world_x), r[A14], 0);
    wr_long(c, a.world_x, r[A0]);
    r[A12] -= c->fs[1];
    store_field(c, r[A12], 1, r[A14]);
    native::hit(pan);
    return sleep(c, a.prcslp, 1, a.camera_wake);
}
int camera_wake(gsp_t *c)
{
    if (!call_cpp<update_main_background>(c)) return 1;
    auto &r = c->r;
    r[A14] = load_field(c, r[A12], 1);
    r[A12] += c->fs[1];
    set_result_flags(c, r[A14]);
    return --r[A9] ? move_camera(c) : finish_scroll(c);
}
int begin_camera(gsp_t *c, uint32_t fighter)
{
    push_process_return(c, a.after_scroll);
    auto &r = c->r;
    r[A14] = rd_long(c, a.world_x);
    r[A0] = gsp_srl(c, r[A14], 16);
    gsp_sub(c, r[A0], 1322 - 100, 0);
    if (static_cast<int32_t>(r[A0]) >= 1322 - 100) return finish_scroll(c);
    const auto fighter_x = rd_long(c, fighter + P::OBJ_XPOS);
    const auto midpoint = gsp_srl(c, gsp_add(c, fighter_x, 1200u << 16, 0), 1);
    r[A14] = gsp_sra(c, gsp_sub(c, midpoint, fighter_x, 0), 5);
    r[A9] = 32;
    set_result_flags(c, 32);
    return move_camera(c);
}
int begin_finish(gsp_t *c, uint32_t fighter)
{
    auto &r = c->r;
    if (c->fs[1] == 32) {
        r[A0] = opponent_mode(c, fighter);
    } else {
        // Unusual legacy field widths truncate the restored owner.
        save_register(c, r[A13]);
        r[A0] = opponent_mode(c, fighter);
        r[A13] = restore_register(c);
    }
    if (gsp_sub(c, r[A0], P::MODE_DEAD, 0)) return restart(c);
    r[A14] = fighter_word(c, fighter, FighterWord::team);
    r[A0] = rd_word(c, a.pins[r[A14] != 0]);
    gsp_sub(c, r[A0], 2, 0);
    if (static_cast<int32_t>(r[A0]) < 2) { native::hit(pending); return restart(c); }
    r[A14] = fighter_word(c, fighter, FighterWord::control_type);
    set_result_flags(c, r[A14]);
    if (r[A14]) { native::hit(refused); return die(c, a.sucide); }
    r[A14] = rd_word(c, fighter + P::RING_TIME);
    set_result_flags(c, r[A14]);
    if (static_cast<int32_t>(r[A14]) < 0) { native::hit(refused); return die(c, a.sucide); }
    r[A14] = rd_word(c, fighter + P::STATUS_FLAGS);
    set_result_flags(c, r[A14]);
    const bool already_pinned = (r[A14] & (1u << P::B_DID_PIN)) != 0;
    c->z = !already_pinned;
    if (already_pinned) { native::hit(refused); return die(c, a.sucide); }
    const auto victim = rd_long(c, fighter + P::WHOIHIT);
    wr_long(c, a.victim, victim);
    for (auto who : {victim, fighter}) {
        r[A14] = rd_word(c, who + P::OBJ_XPOSINT);
        gsp_sub(c, r[A14], eq::ring::RING_X_CENTER + 100, 0);
        if (static_cast<int32_t>(r[A14]) > static_cast<int32_t>(eq::ring::RING_X_CENTER + 100)) { native::hit(far); return die(c, a.sucide); }
    }
    wr_word(c, a.active, 1);
    r[A0] = victim;
    r[A14] = (rd_long(c, victim + P::STATUS_FLAGS) & ~P::M_DO_BUCKOFF) | P::M_NO_BUCKOFF;
    wr_long(c, victim + P::STATUS_FLAGS, r[A14]);
    return begin_camera(c, fighter);
}

template<unsigned step>
int input(gsp_t *c)
{
    constexpr uint32_t edges[] = {G::J_UP, G::J_DOWN, G::B_PUNCH};
    const auto window = resume_input_window(c);
    const auto result = read_switch_edge(c, window, edges[step], step == 2 ? G::J_ALL : 0);
    if (result == SwitchEdge::waiting) return sleep(c, a.prcslp, 1, a.input[step]);
    if (result != SwitchEdge::matched) return restart(c);
    if constexpr (step == 2) return begin_finish(c, window.fighter);
    else {
        if constexpr (step == 0) { publish_input_window(c, eq::display::TSEC); set_result_flags(c, eq::display::TSEC); }
        return sleep(c, a.prcslp, 1, a.input[step + 1]);
    }
}
int settle(gsp_t *c)
{
    c->r[A14] = a.raising;
    set_result_flags(c, a.raising);
    wr_long(c, resume_input_window(c).fighter + P::SPECIAL_MOVE_ADDR, a.raising);
    return sleep(c, a.prcslp, 5, a.completion);
}
int completion(gsp_t *c)
{
    c->r[A14] = rd_word(c, a.complete);
    set_result_flags(c, c->r[A14]);
    if (!c->r[A14]) { native::hit(wait_done); return sleep(c, a.prcslp, 5, a.completion); }
    wr_word(c, a.active, 0);
    c->r[A14] = 0;
    c->r[A0] = G::FIREWRK_PID;
    set_result_flags(c, c->r[A0]);
    if (!call_cpp<remove_process_class>(c)) return 1;
    native::hit(end);
    return die(c, a.sucide);
}
}
bool register_coffin_finish(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_ptrs(s); bind_process_lists(s); bind_background_scene(s); bind_random(s);
    a = {s("PRCSLP"), s("SUCIDE"), s("und_finish_move1"), s("TAKER::__blk213.reset.wake"),
        {s("TAKER::lp?216.wake"),s("TAKER::lp?218.wake"),s("TAKER::lp?220.wake")},
        s("TAKER::__blk213#is_p1.after_adjust_view"), s("TAKER::__blk206.mv_loop.wake"),
        s("TAKER::__blk213.is_p1.wake"), s("TAKER::__blk213.fdone_wait.wake"),
        s("shake_world"), s("TAKER::__blk202.sw_loop.wake"), s("WORLDTLX"), s("WORLDTLY"),
        s("und_2_raise_dead_anim"), s("in_finish_move"), s("close_the_door"), s("guy_up"), s("guy_in"),
        s("dead_wrestler"), s("finish_completed"), {s("p1pins"),s("p2pins")}};
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : std::initializer_list<std::pair<uint32_t,gsp_native_fn>>{
        {a.entry,start}, {a.reset,[](gsp_t *c){ return sleep(c,a.prcslp,1,a.input[0]); }},
        {a.input[0],input<0>},{a.input[1],input<1>},{a.input[2],input<2>},{a.camera_wake,camera_wake},
        {a.settle,settle},{a.completion,completion},{a.shake,shake_start},{a.shake_wake,shake_step}}) {
        if (!register_native_entry(addr, fn,"coffin finish")) { error = "cannot register coffin finish"; return false; }
    }
    return true;
}
}

// FIREWORK.ASM: the title celebration's explosions and flares, the drones knocked out, and the camera's pan around
// the fireworks with the congratulations (calc_dxdy, move_camera, check_camera_position, print_congrats).
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/mproc.h"
#include "game/match_flow.h"
#include "game/ladder_match.h"
#include "game/text_render.h"
#include "game/background.h"
#include "game/crowd_tracks.h"
#include "game/sound_port.h"
#include "game/game.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
constexpr uint32_t kExplosionY = static_cast<uint32_t>(-260 - 48), kExplosionSound = 1252;

struct {
    uint32_t prcslp, sucide, tables, palettes, flare, flare2, fizzle, wakes[4], processes, world_x, world_y,
        ticks, dx, dy, targ_x, targ_y, final_x, final_y, p1x, p2x, p1y, p2y, pan_status, pan_down, points,
        rumble, setups, strings, objid, pan_wakes[5];
} a;

native::Probe explosion("animate_fwexp"), explosion_end("animate_fwexp: done"), flare("firework_flare"),
    flare_again("firework_flare: again"), fizzle("firework_flare: fizzle"), knocked("knockout_drones: a drone"),
    near_x("check_camera_position: x reached"), near_y("check_camera_position: y reached"), pan("pan_around"),
    pan_text("pan_around: congratulations"), pan_rumble("pan_around: 2 on 8"), pan_8("pan_around: 1 on 8"),
    pan_back("pan_around: back down"), congrats("print_congrats");

uint32_t ld(gsp_t *c, uint32_t at) { return load_field(c, at, 1); }
void st(gsp_t *c, uint32_t at, uint32_t v) { store_field(c, at, 1, v); }

uint32_t random_below(gsp_t *c, uint32_t range)
{
    return draw_zero_to(c, range);
}

bool change_image(gsp_t *c)
{
    c->r[A1] = c->r[A10];
    const Frame f(c);
    return quick_animate_object(c);
}

int delete_and_die(gsp_t *c)
{
    {
        const Frame f(c);
        if (!delete_object(c, c->r[A8])) return 1;
    }
    return die(c, a.sucide);
}

// #animate_fwexp (a process): an explosion at random in the sky, its frames falling 4 a tick.
int explode(gsp_t *c)
{
    auto &r = c->r;
    native::hit(explosion);
    r[A9] = gsp_add(c, random_below(c, 96), kExplosionY, 0);
    r[A10] = gsp_add(c, random_below(c, 350), 850, 0);
    r[A3] = gsp_add(c, random_below(c, 0x200), 0x700, 0);
    r[A0] = gsp_add(c, random_below(c, 1) << 5, a.tables, 0);
    r[A11] = ld(c, r[A0]);
    r[A2] = ld(c, r[A11]);
    r[A11] += 32;
    r[A4] = eq::sys::DMAWNZ | D::M_3D;
    r[A5] = eq::game::CLSNEUT;
    r[A6] = r[A7] = 0;
    r[B0] = ld(c, (random_below(c, 4) << 5) + a.palettes);
    r[A1] = r[A9] << 16;
    r[A0] = r[A10] << 16;
    if (!call_cpp<begin_palette_object>(c) || !call_sound_word(c, kExplosionSound)) return 1;
    r[A10] = rd_word(c, r[A8] + D::OCTRL);
    r[A9] = rd_word(c, r[A8] + D::OYPOS);
    return sleep(c, a.prcslp, 1, a.wakes[0]);
}
int explode_tick(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = ld(c, r[A11]);
    r[A11] += 32;
    if (!r[A0]) {
        native::hit(explosion_end);
        return delete_and_die(c);
    }
    if (!change_image(c)) return 1;
    r[A9] = gsp_add(c, r[A9], 4, 0);
    wr_word(c, r[A8] + D::OYPOS, r[A9]);
    return sleep(c, a.prcslp, 1, a.wakes[0]);
}

// firework_flare (a process, a9 [y,x]): after up to 26 ticks a flare there, burning until fizzle_flare, then out.
int flare_start(gsp_t *c)
{
    native::hit(flare);
    return sleep(c, a.prcslp, gsp_add(c, random_below(c, 25), 1, 0), a.wakes[1]);
}
int flare_frames(gsp_t *c)
{
    auto &r = c->r;
    for (;;) {
        r[A0] = ld(c, r[A9]);
        r[A9] += 32;
        if (r[A0]) break;
        r[A9] = rd_word(c, a.fizzle);
        if (r[A9]) {
            native::hit(fizzle);
            r[A9] = a.flare2;
            return sleep(c, a.prcslp, 4, a.wakes[3]);
        }
        native::hit(flare_again);
        r[A9] = a.flare2;
    }
    if (!change_image(c)) return 1;
    return sleep(c, a.prcslp, 2, a.wakes[2]);
}
int flare_lit(gsp_t *c)
{
    auto &r = c->r;
    r[B0] = ld(c, (random_below(c, 4) << 5) + a.palettes);
    r[A0] = r[A9] & 0xFFFF0000u;
    r[A1] = r[A9] << 16;
    r[A9] = a.flare;
    r[A2] = ld(c, r[A9]);
    r[A9] += 32;
    r[A3] = 0x810;
    r[A4] = eq::sys::DMAWNZ | D::M_3D;
    r[A5] = eq::game::CLSFRWK;
    r[A6] = r[A7] = 0;
    if (!call_cpp<begin_palette_object>(c)) return 1;
    r[A10] = rd_word(c, r[A8] + D::OCTRL);
    return sleep(c, a.prcslp, 2, a.wakes[2]);
}
int flare_fizzle(gsp_t *c)
{
    auto &r = c->r;
    if (r[A9] == a.flare) return delete_and_die(c);
    r[A9] -= 32;
    r[A0] = ld(c, r[A9]);
    if (!change_image(c)) return 1;
    return sleep(c, a.prcslp, 4, a.wakes[3]);
}

} // namespace

// knockout_drones: the drone wrestlers' processes put to sleep for good.

void knockout_drones(gsp_t *c, uint32_t processes)
{
    auto &r = c->r;
    r[A9] = processes;
    for (;;) {
        r[A8] = load_wrestler_at_slot(c, r[A9]);
        r[A9] += 32;
        if (!r[A8]) return;
        r[A14] = fighter_word(c, r[A8], FighterWord::control_type);
        if (!r[A14]) continue;
        native::hit(knocked);
        r[A14] = 0x7FFF;
        set_process_ticks(c, r[A8], r[A14]);
    }
}

// calc_dxdy: the camera's step a tick from p1 to p2 in `ticks` (a8-a11 kept).
void camera_steps(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t keep[] = {r[A8], r[A9], r[A10], r[A11]};
    set_stack_pointer(c, stack_pointer(c) - 4 * 32);
    r[A8] = a.p1x;
    r[A10] = ld(c, a.ticks);
    for (uint32_t axis = 0; axis < 2; ++axis) {
        r[A11] = ld(c, r[A8] + 32 * axis);
        r[A9] = gsp_sub(c, ld(c, r[A8] + 64 + 32 * axis), r[A11], 0);
        r[A9] = signed_quotient(c, r[A9], r[A10]);
        st(c, axis ? a.dy : a.dx, r[A9]);
    }
    set_stack_pointer(c, stack_pointer(c) + 4 * 32);
    r[A8] = keep[0];
    r[A9] = keep[1];
    r[A10] = keep[2];
    r[A11] = keep[3];
}

// move_camera: the world moved a step (a0 kept).
void camera_move(gsp_t *c)
{
    auto &r = c->r;
    for (auto [world, step] : {std::pair{a.world_x, a.dx}, std::pair{a.world_y, a.dy}}) {
        r[A14] = gsp_add(c, ld(c, world), ld(c, step), 0);
        st(c, world, r[A14]);
    }
}

// check_camera_position: each axis within 3 of its target stops (a0 kept).
void camera_check(gsp_t *c)
{
    auto &r = c->r;
    const auto keep = r[A0];
    for (int axis = 0; axis < 2; ++axis) {
        r[A14] = gsp_sra(c, ld(c, axis ? a.world_y : a.world_x), 16);
        r[A0] = rd_word(c, axis ? a.targ_y : a.targ_x);
        const auto t = gsp_sub(c, r[A14], r[A0], 0);
        r[A14] = static_cast<int32_t>(t) < 0 ? 0u - t : t;
        gsp_sub(c, r[A14], 3, 0);
        if (static_cast<int32_t>(r[A14]) <= 3) {
            native::hit(axis ? near_y : near_x);
            r[A14] = 0;
            st(c, axis ? a.dy : a.dx, 0);
        }
    }
    r[A0] = keep;
}

namespace {
// print_congrats: the congratulations for a14 (0: 1 on 3, 1: 1 on 8, 2: 2 on 8), CLSMK3 (a8-a11 kept).
bool print_congrats(gsp_t *c)
{
    auto &r = c->r;
    native::hit(congrats);
    const uint32_t keep[] = {r[A8], r[A9], r[A10], r[A11]};
    set_stack_pointer(c, stack_pointer(c) - 4 * 32);
    r[A14] <<= 5;
    r[A9] = ld(c, a.setups + r[A14]);
    r[A10] = ld(c, a.strings + r[A14]);
    for (;;) {
        r[A8] = ld(c, r[A9]);
        r[A9] += 32;
        if (!r[A8]) break;
        r[A11] = ld(c, r[A10]);
        r[A10] += 32;
        if (!call_cpp<setup_message>(c, {{A2, r[A8]}})) return false;
        r[A4] = eq::game::CLSMK3;
        wr_word(c, a.objid, r[A4]);
        r[A4] = r[A11];
        if (!call_cpp<print_centered_text>(c)) return false;
    }
    set_stack_pointer(c, stack_pointer(c) + 4 * 32);
    r[A8] = keep[0];
    r[A9] = keep[1];
    r[A10] = keep[2];
    r[A11] = keep[3];
    return true;
}

// A camera tick: moved, the background, SLEEPK 1.
int camera_tick(gsp_t *c, uint32_t wake)
{
    {
        const Frame f(c);
        camera_move(c);
    }
    if (!call_cpp<update_main_background>(c)) return 1;
    return sleep(c, a.prcslp, 1, wake);
}

// After it: the crowd cheers (PUSH a0-a9), the camera checked; true when it has stopped.
bool camera_cheered(gsp_t *c, bool &stopped)
{
    auto &r = c->r;
    uint32_t keep[10];
    for (int i = 0; i < 10; ++i) keep[i] = r[A0 + i];
    set_stack_pointer(c, stack_pointer(c) - 10 * 32);
    r[A3] = 1;
    if (!call_cpp<crowd_cheer>(c)) return false;
    set_stack_pointer(c, stack_pointer(c) + 10 * 32);
    for (int i = 0; i < 10; ++i) r[A0 + i] = keep[i];
    {
        const Frame f(c);
        camera_check(c);
    }
    r[A14] = ld(c, a.dx) | ld(c, a.dy);
    stopped = !r[A14];
    return true;
}

// pan_around (a process): the camera through panning_points with the congratulations, then back down.
int pan_start(gsp_t *c)
{
    native::hit(pan);
    return sleep(c, a.prcslp, eq::display::TSEC / 2, a.pan_wakes[0]);
}

int pan_segment(gsp_t *c)
{
    auto &r = c->r;
    st(c, a.ticks, ld(c, r[A8]));
    r[A8] += 32;
    for (auto [end, target] : {std::pair{a.p2x, a.targ_x}, std::pair{a.p2y, a.targ_y}}) {
        r[A14] = ld(c, r[A8]);
        r[A8] += 32;
        st(c, end, r[A14]);
        r[A14] >>= 16;
        wr_word(c, target, r[A14]);
    }
    r[A10] = 15;
    {
        const Frame f(c);
        camera_steps(c);
    }
    return camera_tick(c, a.pan_wakes[1]);
}

int pan_begin(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, a.pan_status, 0);
    r[A14] = ld(c, a.world_x);
    st(c, a.final_x, r[A14]);
    st(c, a.p1x, r[A14]);
    r[A14] = ld(c, a.world_y);
    st(c, a.final_y, r[A14]);
    st(c, a.p1y, r[A14]);
    r[A8] = a.points;
    return pan_segment(c);
}

int pan_back_down(gsp_t *c);

int pan_text_up(gsp_t *c)
{
    auto &r = c->r;
    st(c, a.p1x, ld(c, a.p2x));
    st(c, a.p1y, ld(c, a.p2y));
    if (rd_word(c, a.pan_down)) return pan_back_down(c);
    r[A14] = ld(c, r[A8]);
    if (r[A14]) return pan_segment(c);
    if (!rd_word(c, a.pan_down)) {
        r[A8] = a.points;
        return pan_segment(c);
    }
    return pan_back_down(c);
}

int pan_moved(gsp_t *c)
{
    bool stopped = false;
    if (!camera_cheered(c, stopped)) return 1;
    if (!stopped) return camera_tick(c, a.pan_wakes[1]);
    if (rd_word(c, a.pan_status)) return pan_text_up(c);
    return sleep(c, a.prcslp, 5, a.pan_wakes[2]);
}

int pan_congratulate(gsp_t *c)
{
    auto &r = c->r;
    native::hit(pan_text);
    wr_word(c, a.pan_status, 1);
    if (rd_word(c, a.rumble)) {
        native::hit(pan_rumble);
        r[A14] = 2;
    } else {
        const bool final = eight_on_one(c);
        if (final) native::hit(pan_8);
        r[A14] = final ? 1 : 0;
    }
    {
        const Frame f(c);
        if (!print_congrats(c)) return 1;
    }
    return sleep(c, a.prcslp, 2, a.pan_wakes[3]);
}

int pan_back_down(gsp_t *c)
{
    auto &r = c->r;
    native::hit(pan_back);
    {
        const Frame f(c);
        delete_objects_by_id(c, eq::game::CLSMK3);
    }
    for (auto [final_at, end, target] :
         {std::tuple{a.final_x, a.p2x, a.targ_x}, std::tuple{a.final_y, a.p2y, a.targ_y}}) {
        r[A14] = ld(c, final_at);
        st(c, end, r[A14]);
        r[A14] >>= 16;
        wr_word(c, target, r[A14]);
    }
    r[A14] = eq::display::TSEC;
    st(c, a.ticks, r[A14]);
    {
        const Frame f(c);
        camera_steps(c);
    }
    return camera_tick(c, a.pan_wakes[4]);
}

int pan_down_moved(gsp_t *c)
{
    bool stopped = false;
    if (!camera_cheered(c, stopped)) return 1;
    if (!stopped) return camera_tick(c, a.pan_wakes[4]);
    return die(c, a.sucide);
}
} // namespace

bool register_fireworks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_text_render(s);
    bind_background_scene(s);
    bind_crowd_cheer(s);
    bind_sound_port(s);
    bind_object_lists(s);
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.tables = s("__blk185#fwexp_tbl");
    a.palettes = s("__blk185#fw_pals");
    a.flare = s("__blk185#flare_anim");
    a.flare2 = s("__blk185#flare_anim2");
    a.fizzle = s("fizzle_flare");
    a.wakes[0] = s("FIREWORK::__blk185.animate_loop.wake");
    a.wakes[1] = s("FIREWORK::firework_flare.wake");
    a.wakes[2] = s("FIREWORK::__blk185.flare_loop.wake");
    a.wakes[3] = s("FIREWORK::__blk185.ff_loop.wake");
    a.processes = s("process_ptrs");
    a.world_x = s("WORLDTLX");
    a.world_y = s("WORLDTLY");
    a.ticks = s("ticks");
    a.dx = s("dx");
    a.dy = s("dy");
    a.targ_x = s("targ_x");
    a.targ_y = s("targ_y");
    a.final_x = s("final_x");
    a.final_y = s("final_y");
    a.p1x = s("p1x");
    a.p1y = s("p1y");
    a.p2x = s("p2x");
    a.p2y = s("p2y");
    a.pan_status = s("pan_status");
    a.pan_down = s("pan_down");
    a.points = s("panning_points");
    a.rumble = s("royal_rumble");
    bind_ladder_match(s);
    a.setups = s("__blk251#congrats_setup_tbl");
    a.strings = s("__blk251#congrats_str_tbl");
    a.objid = s("mess_objid");
    a.pan_wakes[0] = s("FIREWORK::pan_around.wake");
    a.pan_wakes[1] = s("FIREWORK::__blk237.next_move.wake1");
    a.pan_wakes[2] = s("FIREWORK::__blk237.next_move.wake2");
    a.pan_wakes[3] = s("FIREWORK::__blk237.pcx.wake");
    a.pan_wakes[4] = s("FIREWORK::__blk237.npb_move.wake");
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("__blk185#animate_fwexp"), explode},
        {a.wakes[0], explode_tick},
        {s("firework_flare"), flare_start},
        {a.wakes[1], flare_lit},
        {a.wakes[2], flare_frames},
        {a.wakes[3], flare_fizzle},
        {s("knockout_drones"), [](gsp_t *c) { knockout_drones(c, a.processes); return returns(c); }},
        {s("calc_dxdy"), [](gsp_t *c) { camera_steps(c); return returns(c); }},
        {s("move_camera"), [](gsp_t *c) { camera_move(c); return returns(c); }},
        {s("check_camera_position"), [](gsp_t *c) { camera_check(c); return returns(c); }},
        {s("print_congrats"), [](gsp_t *c) { return print_congrats(c) && !c->stop ? returns(c) : 1; }},
        {s("pan_around"), pan_start},
        {a.pan_wakes[0], pan_begin},
        {a.pan_wakes[1], pan_moved},
        {a.pan_wakes[2], pan_congratulate},
        {a.pan_wakes[3], pan_text_up},
        {a.pan_wakes[4], pan_down_moved},
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!register_native_entry(address, fn, "fireworks")) {
            error = "cannot register the fireworks";
            return false;
        }
    return true;
}
} // namespace wwf::game

// PROGRESS.ASM: camera flash processes during matches and on the prematch screens.
#include "game/mproc.h"
#include "game/objects.h"
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t flag, reduce, top, status, opponents, series, flash, percent, sleep, die;
} arena;
uint32_t series_wake, camera_check_wake, camera_cooldown_wake;
native::Probe normal("START_FLASHES: normal"), high("START_HI_FLASHES: high"),
    skip("SET_GAME_FLASHES: gated"), tick("SET_GAME_FLASHES2: a tick"), spawned("SET_GAME_FLASHES2: a flash");

template<bool High>
bool request_flashes(gsp_t *c)
{
    // The original callers can inspect A0, A14 and the flags on the early returns.
    c->r[A0] = rd_word(c, arena.flag);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (c->r[A0]) return true;
    c->r[A14] = rd_word(c, arena.reduce);
    GSP_NZ(c, c->r[A14]);
    if (c->r[A14]) return true;
    if (!High) {
        c->r[A0] = rd_long(c, arena.top);
        gsp_sub(c, c->r[A0], 0x19c000, 0);
        if (static_cast<int32_t>(c->r[A0]) > 0x19c000) return true;
    }
    native::hit(High ? high : normal);
    c->r[A8] = High ? 40 : 18;
    c->r[A9] = High ? 1000 : 500;
    if (!create(c, eq::game::FLASH_PID, arena.series)) return false;
    c->r[A0] = 1;
    wr_word(c, arena.flag, 1);
    return true;
}

template<bool High>
int flash_request_entry(gsp_t *c)
{
    return request_flashes<High>(c) ? returns(c) : 1;
}

native::Probe check_height("maybe_do_flashes: a check"), request_high("maybe_do_flashes: high camera"),
              stop_checking("maybe_do_flashes: reduced effects");

int wait_for_high_camera(gsp_t *c)
{
    return sleep(c, arena.sleep, 5, camera_check_wake);
}

int check_high_camera(gsp_t *c)
{
    native::hit(check_height);
    c->r[A1] = rd_word(c, arena.reduce);
    GSP_NZ(c, c->r[A1]);
    c->v = 0;
    if (c->r[A1]) {
        native::hit(stop_checking);
        return die(c, arena.die);
    }
    constexpr uint32_t threshold = 0u - (105u << 16);
    c->r[A0] = rd_long(c, arena.top);
    gsp_sub(c, c->r[A0], threshold, 0);
    if (static_cast<int32_t>(c->r[A0]) > static_cast<int32_t>(threshold))
        return wait_for_high_camera(c);
    native::hit(request_high);
    {
        Frame frame(c);
        if (!request_flashes<true>(c)) return 1;
    }
    return sleep(c, arena.sleep, 30, camera_cooldown_wake);
}

int end_series(gsp_t *c)
{
    c->r[A0] = 0;
    c->z = 1;
    wr_word(c, arena.flag, 0);
    return die(c, arena.die);
}

int flash_tick(gsp_t *c)
{
    native::hit(tick);
    if (c->r[A9] == 1000 || (rd_word(c, eq::gsp::HCOUNT) & 1u)) {
        native::hit(spawned);
        if (!create(c, 0, arena.flash)) return 1;
    }
    return sleep(c, arena.sleep, 2, series_wake);
}

int check_match(gsp_t *c)
{
    if (rd_word(c, arena.status) != 3 && static_cast<int32_t>(rd_word(c, arena.opponents)) >= 2) {
        native::hit(skip);
        return end_series(c);
    }
    if (!call(c, arena.percent, {{A0, c->r[A9]}})) return 1;
    return c->c || c->z ? end_series(c) : flash_tick(c);
}

int wake_flash(gsp_t *c)
{
    return --c->r[A8] ? flash_tick(c) : end_series(c);
}
struct {
    uint32_t left, state, image, sound, first, second;
    uint32_t process, script, wake, discard, repeat;
} camera;
native::Probe game_flash("RANDOM_GAME_FLASHES"), ladder_flash("RANDOM_FLASHES"),
    shifted("RANDOM_GAME_FLASHES: shifted off the middle"), above_view("RANDOM_GAME_FLASHES: off the top: none"),
    shutter("RANDOM_GAME_FLASHES: a sound"), watcher("DO_FLASH: a crowd flash"), crowd_flash("DO_CROWD_FLASH: a flash");

uint32_t roll(gsp_t *c, uint32_t limit)
{
    Frame frame(c);
    c->r[A0] = limit;
    rndrng0(c);
    return c->r[A0];
}

template<bool InMatch>
int camera_flash(gsp_t *c)
{
    native::hit(InMatch ? game_flash : ladder_flash);
    const auto limit = InMatch ? 30u - rd_word(c, arena.top + 16) : 200u;
    const auto y = roll(c, limit);
    uint32_t x;
    {
        Frame saved_y(c); // PUSH A0 across the second random draw. RNDRNG0 samples SP.
        x = roll(c, 400);
    }
    if (InMatch) {
        const auto world_x = static_cast<int32_t>(rd_word(c, camera.left + 16) + x);
        if (world_x >= 1000 && world_x <= 1088) {
            native::hit(shifted);
            (void)rd_word(c, eq::gsp::HCOUNT); // ORI 2 always chooses the left shift.
            x -= 88;
        }
    }
    if (static_cast<int32_t>(y) < 0) {
        native::hit(above_view);
        return die(c, arena.die);
    }
    if (!call_cpp<begin_world_object>(c, {{A0, x << 16}, {A1, y << 16}, {A2, camera.image}, {A3, 89},
                                {A4, eq::sys::DMAWNZ}, {A5, 0}, {A6, 0}, {A7, 0}})) return 1;
    if (rd_word(c, camera.state) != eq::game::INGAME) {
        if (!call(c, arena.percent, {{A0, 500}})) return 1;
        if (!c->c && !c->z) {
            native::hit(shutter);
            const auto sound = 0x4a + roll(c, 2);
            if (!call(c, camera.sound, {{A0, sound}, {A3, sound}})) return 1;
        }
    }
    const auto script = rd_word(c, eq::gsp::HCOUNT) & 1u ? camera.second : camera.first;
    // TODO(crowd_animation): call -> C++
    { const Frame frame(c); if (!setup_crowd_animation(c, script)) return 1; }
    return start_crowd_animation(c, camera.discard);
}

int start_crowd_flash(gsp_t *c)
{
    c->r[A14] = rd_word(c, arena.reduce);
    GSP_NZ(c, c->r[A14]);
    c->v = 0;
    if (c->r[A14]) return returns(c);
    if (!gsp_sub(c, rd_word(c, camera.state), eq::game::INPREGAME2, 0)) {
        native::hit(watcher);
        const auto a0 = c->r[A0], a1 = c->r[A1], a7 = c->r[A7], a8 = c->r[A8];
        c->r[A8] = c->r[A0];
        if (!call_cpp<create_process>(c, {{A1, 0}, {A7, camera.process}}, 5)) return 1;
        c->r[A0] = a0;
        c->r[A1] = a1;
        c->r[A7] = a7;
        c->r[A8] = a8;
    }
    return returns(c);
}

int hide_crowd_flash(gsp_t *c)
{
    native::hit(crowd_flash);
    const auto y = c->r[A8] + eq::display::OYPOS;
    wr_word(c, y, rd_word(c, y) - 250);
    return sleep(c, arena.sleep, roll(c, 80) + 1, camera.wake);
}

int show_crowd_flash(gsp_t *c)
{
    // TODO(crowd_animation): call -> C++
    { const Frame frame(c); if (!setup_crowd_animation(c, camera.script)) return 1; }
    const auto y = c->r[A8] + eq::display::OYPOS;
    wr_word(c, y, rd_word(c, y) + 250);
    return start_crowd_animation(c, camera.repeat);
}

} // namespace

int resume_flash_parent(gsp_t *c, uint32_t parent)
{
    if (parent == camera.repeat) return hide_crowd_flash(c);
    if (parent == camera.discard) {
        if (!call_cpp<remove_foreground_object>(c, {{A0, c->r[A8]}})) return 1;
        return die(c, arena.die);
    }
    c->pc = parent; // RETP for existing JSRP callers.
    return 1;
}

bool register_arena_flashes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_lists(s);
    bind_object_lists(s);
    series_wake = s("PROGRESS::NO_CREATE_RANDOM_G.wake");
    camera_check_wake = s("WRESTLE2::__blk463.top.wake1");
    camera_cooldown_wake = s("WRESTLE2::__blk463.top.wake2");
    camera = {s("WORLDTLX"), s("GAMSTATE"), s("flash1"), s("triple_sound"),
              s("FLASH_TYPE_1"), s("FLASH_TYPE_2"),
              s("DO_CROWD_FLASH"), s("CROWD_FLASH_ANIM"), s("PROGRESS::DO_CROWD_FLASH.wake"),
              s("dont_bother") - 48, s("ANIM_CROWD") - 48};
    if (camera.discard != s("__blk318#1") + 144 || camera.repeat != camera.wake + 288) {
        error = "PROGRESS: flash process return moved";
        return false;
    }
    arena = {s("FLASH_FLAG"), s("reduce_bog"), s("WORLDTLY"), s("PSTATUS"), s("NUM_OPPS"), s("SET_GAME_FLASHES"),
             s("RANDOM_GAME_FLASHES"), s("RNDPER"), s("PRCSLP"), s("SUCIDE")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("maybe_do_flashes"), wait_for_high_camera, "maybe_do_flashes"},
        {camera_check_wake, check_high_camera, "maybe_do_flashes: check"},
        {camera_cooldown_wake, wait_for_high_camera, "maybe_do_flashes: cooldown"},
        {s("DO_FLASH"), start_crowd_flash, "DO_FLASH"}, {camera.process, hide_crowd_flash, "DO_CROWD_FLASH"},
        {camera.wake, show_crowd_flash, "DO_CROWD_FLASH: wake"},
        {arena.flash, camera_flash<true>, "RANDOM_GAME_FLASHES"}, {s("RANDOM_FLASHES"), camera_flash<false>, "RANDOM_FLASHES"},
        {s("START_FLASHES"), flash_request_entry<false>, "START_FLASHES"}, {s("START_HI_FLASHES"), flash_request_entry<true>, "START_HI_FLASHES"},
        {arena.series, check_match, "SET_GAME_FLASHES"},
        {series_wake, wake_flash, "SET_GAME_FLASHES2: wake"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

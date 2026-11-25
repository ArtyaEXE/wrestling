// PROGRESS.ASM: camera flash processes during matches and on the prematch screens.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t flag, reduce, top, status, opponents, series, flash, getprc, percent, sleep, die;
} arena;
constexpr uint32_t kNormalStarted = 0xff9b0380u, kHighStarted = 0xff9b0510u, kAfterChance = 0xff9b0660u,
                   kAfterFlash = 0xff9b0760u, kWake = 0xff9b07b0u;
native::Probe normal("START_FLASHES: normal"), high("START_HI_FLASHES: high"),
    skip("SET_GAME_FLASHES: gated"), tick("SET_GAME_FLASHES2: a tick"), spawned("SET_GAME_FLASHES2: a flash");

template<bool High>
int request_flashes(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, arena.flag, 0);
    if (c->r[A0]) return returns(c);
    c->r[A14] = native::mov_ld(c, arena.reduce, 0);
    if (c->r[A14]) return returns(c);
    if constexpr (!High) {
        c->r[A0] = gsp_ld(c, arena.top, 1);
        gsp_sub(c, c->r[A0], 0x19c000u, 0);
        if (native::is_gt(c)) return returns(c);
    }
    native::hit(High ? high : normal);
    c->r[A8] = High ? 40 : 18;
    c->r[A9] = High ? 1000 : 500;
    c->r[A1] = eq::game::FLASH_PID;
    c->r[A7] = native::mov(c, arena.series);
    return native::call_original(c, arena.getprc, High ? kHighStarted : kNormalStarted);
}

int mark_started(gsp_t *c)
{
    c->r[A0] = 1;
    gsp_st(c, arena.flag, 0, 1);
    return returns(c);
}

int end_series(gsp_t *c)
{
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, arena.flag, 0, 0);
    return die(c, arena.die);
}

int check_match(gsp_t *c)
{
    c->r[A0] = rd_word(c, arena.status);
    if (gsp_sub(c, c->r[A0], 3, 0)) {
        c->r[A0] = rd_word(c, arena.opponents);
        gsp_sub(c, c->r[A0], 2, 0);
        if (native::is_ge(c)) {
            native::hit(skip);
            return end_series(c);
        }
    }
    c->r[A0] = native::mov(c, c->r[A9]);
    return native::call_original(c, arena.percent, kAfterChance);
}

int wait_flash(gsp_t *c)
{
    c->r[A0] = native::mov(c, 2);
    return sleep(c, arena.sleep, c->r[A0], kWake);
}

int flash_tick(gsp_t *c)
{
    native::hit(tick);
    if (gsp_sub(c, c->r[A9], 1000, 0)) {
        const auto sample = native::in_word(c, native::kInHcount, 0xc00001c0u);
        c->r[A0] = gsp_srl(c, sample, 1);
        if (!c->c) return wait_flash(c);
    }
    native::hit(spawned);
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, arena.flash);
    return native::call_original(c, arena.getprc, kAfterFlash);
}

int chance_checked(gsp_t *c)
{
    return c->c || c->z ? end_series(c) : flash_tick(c);
}

int wake_flash(gsp_t *c)
{
    return --c->r[A8] ? flash_tick(c) : end_series(c);
}
struct {
    uint32_t left, state, random, begin, image, sound, setup, crowd, remove, first, second;
} camera;
constexpr uint32_t kGameY = 0xff9b08d0u, kGameX = 0xff9b0930u, kLadderY = 0xff9b0ae0u, kLadderX = 0xff9b0b40u,
                   kCreated = 0xff9b0c70u, kSoundChance = 0xff9b0d20u, kSoundChoice = 0xff9b0d80u,
                   kNoSounds = 0xff9b0de0u, kSetup = 0xff9b0eb0u, kDelete = 0xff9b0f20u, kDone = 0xff9b0f50u;
native::Probe game_flash("RANDOM_GAME_FLASHES"), ladder_flash("RANDOM_FLASHES"),
    shifted("RANDOM_GAME_FLASHES: shifted off the middle"), above_view("RANDOM_GAME_FLASHES: off the top: none"),
    shutter("RANDOM_GAME_FLASHES: a sound");

int game_flash_position(gsp_t *c)
{
    native::hit(game_flash);
    const auto camera_y = gsp_sra(c, gsp_ld(c, arena.top, 1), 16);
    c->r[A0] = gsp_add(c, 0u - camera_y, 30, 0);
    return native::call_original(c, camera.random, kGameY);
}

int ladder_flash_position(gsp_t *c)
{
    native::hit(ladder_flash);
    c->r[A0] = native::mov(c, 200);
    return native::call_original(c, camera.random, kLadderY);
}

template<uint32_t After>
int choose_x(gsp_t *c)
{
    native::push_l(c, c->r[A0]);
    c->r[A0] = native::mov(c, 400);
    return native::call_original(c, camera.random, After);
}

int create_flash(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = native::pop_l(c);
    if (c->n) {
        native::hit(above_view);
        return die(c, arena.die);
    }
    r[A0] <<= 16;
    r[A1] = gsp_sll(c, r[A1], 16);
    r[A2] = camera.image;
    r[A3] = 89;
    r[A4] = native::mov(c, eq::sys::DMAWNZ);
    r[A5] = r[A6] = r[A7] = 0;
    c->z = 1;
    return native::call_original(c, camera.begin, kCreated);
}

int adjust_game_x(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = rd_word(c, camera.left + 16) + r[A0];
    gsp_sub(c, r[A1], 1000, 0);
    if (!native::is_lt(c)) {
        gsp_sub(c, r[A1], 1088, 0);
        if (!native::is_gt(c)) {
            native::hit(shifted);
            // ORI 2 in the original always selects the negative offset. Its HCOUNT sample still advances the sequence.
            r[A2] = native::in_word(c, native::kInHcount, 0xc00001c0u) | 2;
            r[A1] = uint32_t(-88);
            r[A0] = gsp_add(c, r[A0], r[A1], 0);
        }
    }
    return create_flash(c);
}

int choose_animation(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = native::mov(c, camera.first);
    r[A0] = native::in_word(c, native::kInHcount, 0xc00001c0u);
    c->z = !(r[A0] & 1);
    if (!c->z) r[A1] = native::mov(c, camera.second);
    return native::call_original(c, camera.setup, kSetup);
}

int flash_created(gsp_t *c)
{
    c->r[A0] = rd_word(c, camera.state);
    if (!gsp_sub(c, c->r[A0], eq::game::INGAME, 0)) return choose_animation(c);
    c->r[A0] = native::mov(c, 500);
    return native::call_original(c, arena.percent, kSoundChance);
}

int choose_sound(gsp_t *c)
{
    if (c->c || c->z) return choose_animation(c);
    native::hit(shutter);
    c->r[A0] = native::mov(c, 2);
    return native::call_original(c, camera.random, kSoundChoice);
}

int play_sound(gsp_t *c)
{
    c->r[A0] = gsp_add(c, c->r[A0], 0x4a, 0);
    c->r[A3] = native::mov(c, c->r[A0]);
    return native::call_original(c, camera.sound, kNoSounds);
}

template<uint32_t Return>
int animate_crowd(gsp_t *c)
{
    c->r[A7] = gsp_add(c, Return - 0x60u, 0x60u, 0);
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, c->r[A7]);
    c->pc = camera.crowd;
    return 1;
}

int delete_flash(gsp_t *c)
{
    return native::call_original(c, camera.remove, kDone);
}

int finish_flash(gsp_t *c)
{
    return die(c, arena.die);
}

uint32_t crowd_flash_process, crowd_flash_script;
constexpr uint32_t kWatcherCreated = 0xff9b1430u, kHiddenTime = 0xff9b1510u, kShowFlash = 0xff9b1550u,
                   kImageReady = 0xff9b15a0u, kRepeat = 0xff9b1670u;
native::Probe watcher("DO_FLASH: a crowd flash"), crowd_flash("DO_CROWD_FLASH: a flash");

int restore_watcher(gsp_t *c)
{
    native::pop_regs(c, {A8, A7, A1, A0});
    return returns(c);
}

int start_crowd_flash(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, arena.reduce, 0);
    if (c->r[A14]) return returns(c);
    native::push_regs(c, {A0, A1, A7, A8});
    c->r[A8] = rd_word(c, camera.state);
    if (gsp_sub(c, c->r[A8], eq::game::INPREGAME2, 0)) return restore_watcher(c);
    native::hit(watcher);
    c->r[A8] = c->r[A0];
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, crowd_flash_process);
    return native::call_original(c, arena.getprc, kWatcherCreated);
}

int hide_crowd_flash(gsp_t *c)
{
    native::hit(crowd_flash);
    const auto y = c->r[A8] + eq::display::OYPOS;
    c->r[A0] = gsp_sub(c, rd_word(c, y), 250, 0);
    gsp_st(c, y, 0, c->r[A0]);
    c->r[A0] = native::mov(c, 80);
    return native::call_original(c, camera.random, kHiddenTime);
}

int sleep_hidden(gsp_t *c)
{
    c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
    return sleep(c, arena.sleep, c->r[A0], kShowFlash);
}

int setup_crowd_flash(gsp_t *c)
{
    c->r[A1] = native::mov(c, crowd_flash_script);
    return native::call_original(c, camera.setup, kImageReady);
}

int show_crowd_flash(gsp_t *c)
{
    const auto y = c->r[A8] + eq::display::OYPOS;
    c->r[A0] = gsp_add(c, rd_word(c, y), 250, 0);
    gsp_st(c, y, 0, c->r[A0]);
    return animate_crowd<kRepeat>(c);
}

} // namespace

bool register_arena_flashes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    crowd_flash_process = s("DO_CROWD_FLASH");
    crowd_flash_script = s("CROWD_FLASH_ANIM");
    camera = {s("WORLDTLX"), s("GAMSTATE"), s("RNDRNG0"), s("BEGINOBJW"), s("flash1"), s("triple_sound"),
              s("setup_back_anim"), s("ANIM_CROWD"), s("DELOBJA8"), s("FLASH_TYPE_1"), s("FLASH_TYPE_2")};
    arena = {s("FLASH_FLAG"), s("reduce_bog"), s("WORLDTLY"), s("PSTATUS"), s("NUM_OPPS"), s("SET_GAME_FLASHES"),
             s("RANDOM_GAME_FLASHES"), s("GETPRC"), s("RNDPER"), s("PRCSLP"), s("SUCIDE")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("DO_FLASH"), start_crowd_flash, "DO_FLASH"}, {kWatcherCreated, restore_watcher, "NO_DO_THIS"},
        {crowd_flash_process, hide_crowd_flash, "DO_CROWD_FLASH"}, {kHiddenTime, sleep_hidden, "DO_CROWD_FLASH: wait"},
        {kShowFlash, setup_crowd_flash, "DO_CROWD_FLASH: load animation"},
        {kImageReady, show_crowd_flash, "DO_CROWD_FLASH: show"}, {kRepeat, hide_crowd_flash, "DO_CROWD_FLASH: repeat"},
        {arena.flash, game_flash_position, "RANDOM_GAME_FLASHES"}, {s("RANDOM_FLASHES"), ladder_flash_position, "RANDOM_FLASHES"},
        {kGameY, choose_x<kGameX>, "RANDOM_GAME_FLASHES: choose X"}, {kLadderY, choose_x<kLadderX>, "RANDOM_FLASHES: choose X"},
        {kGameX, adjust_game_x, "RANDOM_GAME_FLASHES: adjust X"}, {kLadderX, create_flash, "RANDOM_2"},
        {kCreated, flash_created, "RANDOM_GAME_FLASHES: object ready"}, {kSoundChance, choose_sound, "RANDOM_GAME_FLASHES: sound chance"},
        {kSoundChoice, play_sound, "RANDOM_GAME_FLASHES: sound"}, {kNoSounds, choose_animation, "RANDOM_GAME_FLASHES: choose animation"},
        {kSetup, animate_crowd<kDelete>, "RANDOM_GAME_FLASHES: play animation"}, {kDelete, delete_flash, "RANDOM_GAME_FLASHES: remove"},
        {kDone, finish_flash, "RANDOM_GAME_FLASHES: finish"},
        {s("START_FLASHES"), request_flashes<false>, "START_FLASHES"}, {s("START_HI_FLASHES"), request_flashes<true>, "START_HI_FLASHES"},
        {kNormalStarted, mark_started, "START_FLASHES: started"}, {kHighStarted, mark_started, "START_HI_FLASHES: started"},
        {arena.series, check_match, "SET_GAME_FLASHES"}, {kAfterChance, chance_checked, "SET_GAME_FLASHES: chance checked"},
        {s("SET_GAME_FLASHES2"), flash_tick, "SET_GAME_FLASHES2"}, {kAfterFlash, wait_flash, "NO_CREATE_RANDOM_G"},
        {kWake, wake_flash, "SET_GAME_FLASHES2: wake"}, {s("NO_CREATE_ANY_FLASH"), end_series, "NO_CREATE_ANY_FLASH"}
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

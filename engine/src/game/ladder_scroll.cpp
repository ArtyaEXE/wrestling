// PROGRESS.ASM: the ladder's horizontal scroll and wrestler animations.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t x, temp_speed, processes, standing, start_pair, buttons;
} ladder;
using native::hit;
using native::Probe;
Probe anim_pair("start_them_doing_stuff"), slowing("SET_SCROLL_SPEED: slowing down"),
    cruising("SET_SCROLL_SPEED: cruising"), button_down("SET_SCROLL_SPEED: button down");

// Each wrestler has two consecutive scripts in the selected animation table.
bool start_pair(gsp_t *c)
{
    hit(anim_pair);
    auto &r = c->r;
    wr_word(c, r[A13] + eq::plyr::ANI_SPEED, 0x100);
    const uint32_t wrestler = rd_word(c, r[A13] + eq::plyr::WRESTLERNUM);
    const auto scripts = r[A2] + (wrestler << 6);
    r[A1] = scripts + 32;
    r[A0] = rd_long(c, scripts);
    {
        const Frame saved_cursor(c), legs_call(c); // PUSH A1, CALLA change_anim1a
        if (!change_anim1a(c)) return false;
    }
    r[A1] = scripts + 64;
    r[A0] = rd_long(c, scripts + 32);
    const Frame torso_call(c);
    return change_anim2a(c);
}

int set_scroll_speed(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t ticks = r[A8];
    if (static_cast<int32_t>(ticks) <= 16) {
        hit(slowing);
        const uint32_t magnitude = static_cast<int32_t>(ticks) < 0 ? 0u - ticks : ticks;
        const uint32_t half_pixels = (16u - magnitude) >> 2;
        r[A9] = (4u << 16) - (half_pixels << 15);
        wr_long(c, ladder.temp_speed, 0);
        const uint32_t scrolling_process = r[A13];
        r[A13] = rd_long(c, ladder.processes);
        r[A2] = ladder.standing;
        bool ok;
        {
            const Frame saved_process(c), pair_call(c); // PUSH A13, CALLR start_them_doing_stuff
            ok = start_pair(c);
        }
        r[A13] = scrolling_process;
        if (!ok) return 1;
    } else {
        hit(cruising);
    }

    r[A5] = r[A9];
    if (!call(c, ladder.buttons)) return 1;
    if (r[A0]) {
        hit(button_down);
        r[A5] <<= 1;
        --r[A8];
    }
    r[A4] = gsp_add(c, rd_long(c, ladder.x), r[A5], 0);
    wr_long(c, ladder.x, r[A4]);
    return returns(c);
}
// The ladder saves its counters on the process stack (A12) across image updates.
struct {
    uint32_t bg, image, speed, sleep, clever, taunt, after_scroll, delete_icon, no_others;
} progress;
constexpr uint32_t kBackgroundReady = 0xff9ba1b0u, kMovingImage = 0xff9ba1f0u, kMovingButtons = 0xff9ba240u,
                   kAfterSpeed = 0xff9ba270u, kMovingWake = 0xff9ba2b0u, kSecondOpponent = 0xff9ba360u,
                   kThirdOpponent = 0xff9ba3f0u, kStillWake = 0xff9ba4f0u, kStillImage = 0xff9ba520u,
                   kStillButtons = 0xff9ba560u, kAfterTaunt = 0xff9ba630u;
Probe moving("progress screen: scrolling tick"), idle_tick("progress screen: still tick"),
    cleanup("progress screen: remove icons after closing"),
    skip("progress screen: button exit"), taunt("progress screen: taunt"), opponent("progress screen: opponent animation");

void process_push(gsp_t *c, uint32_t value)
{
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, value);
}

uint32_t process_pop(gsp_t *c)
{
    const uint32_t value = native::mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    return value;
}

int move_progress(gsp_t *c)
{
    hit(moving);
    return native::call_original(c, progress.bg, kBackgroundReady);
}

template <bool Moving>
int update_images(gsp_t *c)
{
    process_push(c, c->r[A8]);
    if (Moving) process_push(c, c->r[A9]);
    return native::call_original(c, progress.image, Moving ? kMovingImage : kStillImage);
}

template <bool Moving>
int poll_buttons(gsp_t *c)
{
    if (Moving) c->r[A9] = process_pop(c);
    c->r[A8] = process_pop(c);
    return native::call_original(c, ladder.buttons, Moving ? kMovingButtons : kStillButtons);
}

int moving_buttons(gsp_t *c)
{
    if (c->z) return native::call_original(c, progress.speed, kAfterSpeed);
    hit(skip);
    return close_ladder_from_scroll(c);
}

int sleep_moving(gsp_t *c) { return sleep(c, progress.sleep, 1, kMovingWake); }

int sleep_still(gsp_t *c)
{
    hit(idle_tick);
    return sleep(c, progress.sleep, 1, kStillWake);
}

int begin_still(gsp_t *c)
{
    c->r[A13] = native::pop_l(c);
    c->r[A8] = native::mov(c, 90);
    return sleep_still(c);
}

template <unsigned Slot>
int animate_opponent(gsp_t *c)
{
    c->r[A13] = native::mov_ld(c, ladder.processes + Slot * 32, 1);
    if (Slot > 1 && c->z) return begin_still(c);
    hit(opponent);
    c->r[A2] = native::mov(c, progress.clever);
    const uint32_t resume = Slot == 1 ? kSecondOpponent : Slot == 2 ? kThirdOpponent : progress.no_others;
    return native::call_original(c, ladder.start_pair, resume);
}

int moving_wake(gsp_t *c)
{
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    if (!c->n) return move_progress(c);
    native::push_l(c, c->r[A13]);
    return animate_opponent<1>(c);
}

int next_still_tick(gsp_t *c)
{
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    return c->n ? close_ladder_from_scroll(c) : sleep_still(c);
}

int still_buttons(gsp_t *c)
{
    if (!c->z) {
        hit(skip);
        return close_ladder_from_scroll(c);
    }
    if (gsp_sub(c, c->r[A8], 80, 0)) return next_still_tick(c);
    hit(taunt);
    native::push_l(c, c->r[A13]);
    c->r[A13] = gsp_ld(c, ladder.processes, 1);
    c->r[A2] = native::mov(c, progress.taunt);
    return native::call_original(c, ladder.start_pair, kAfterTaunt);
}

int after_taunt(gsp_t *c)
{
    c->r[A13] = native::pop_l(c);
    return next_still_tick(c);
}

enum class Role { Runner, Waiting, Defeated };

struct {
    LoopSleep sleep;
    uint32_t counter, num_opps, old_opps, positions, old_positions, waiting, defeated;
    uint32_t runner_wake, waiting_wake, defeated_wake;
} lineup;
Probe wrestler_tick("get ready screen: a wrestler tick"), waiting_pos("pregame wrestler: waiting opponent"),
    defeated_pos("pregame wrestler: defeated opponent"), runner_pos("pregame wrestler: runner");

template<Role R>
int wrestler_frame(gsp_t *c)
{
    hit(wrestler_tick);
    if constexpr (R == Role::Runner) {
        const auto speed = rd_long(c, ladder.temp_speed);
        if (!call(c, ladder.buttons)) return 1;
        wr_long(c, c->r[A13] + eq::plyr::OBJ_XVEL, c->r[A0] ? speed * 2 : speed);
    }
    if constexpr (R != Role::Defeated) {
        const Frame frame(c);
        wrestler_veladd(c);
        if (c->stop) return 1;
    }
    {
        const Frame frame(c);
        if (!animate_wrestler(c)) return 1;
    }
    const auto wake = R == Role::Runner ? lineup.runner_wake :
                      R == Role::Waiting ? lineup.waiting_wake : lineup.defeated_wake;
    return sleep(c, lineup.sleep, 1, wake);
}

template<Role R>
int place_wrestler(gsp_t *c)
{
    const auto player = c->r[A13];
    const auto facing = R == Role::Runner ? 4u : 8u;
    wr_word(c, player + eq::plyr::FACING_DIR, facing);
    wr_word(c, player + eq::plyr::NEW_FACING_DIR, facing);
    if constexpr (R == Role::Runner) {
        hit(runner_pos);
        c->r[A2] = ladder.standing;
    } else {
        constexpr bool dead = R == Role::Defeated;
        hit(dead ? defeated_pos : waiting_pos);
        if (dead) wr_word(c, player + eq::plyr::STARS_FLAG, 0);
        const auto table = dead ? lineup.old_positions : lineup.positions;
        const auto count = rd_word(c, dead ? lineup.old_opps : lineup.num_opps);
        const auto slot = rd_word(c, player + eq::plyr::PLYRNUM) - (dead ? 4 : 1);
        const auto position = rd_long(c, table + 32 * (count - 1)) + 64 * slot;
        wr_long(c, player + eq::plyr::OBJ_ZPOS, rd_long(c, position));
        const auto x = rd_long(c, position + 32) + (dead ? 0 : 375u << 16);
        wr_long(c, player + eq::plyr::OBJ_XPOS, x);
        wr_long(c, player + eq::plyr::OBJ_YPOS, 100);
        c->r[A2] = dead ? lineup.defeated : lineup.waiting;
    }
    {
        const Frame frame(c);
        if (!start_pair(c)) return 1;
    }
    wr_word(c, player + eq::plyr::FOOT_PCNT, rd_word(c, lineup.counter));
    if constexpr (R == Role::Runner) {
        wr_long(c, player + eq::plyr::OBJ_YPOS, 100);
        wr_long(c, player + eq::plyr::OBJ_ZPOS, 0x470u << 16);
        wr_long(c, player + eq::plyr::OBJ_XPOS, 140u << 16);
        wr_long(c, ladder.temp_speed, 0);
    }
    return wrestler_frame<R>(c);
}

struct {
    uint32_t set_ptr, objects, first_image, palettes, begin_obj, get_palette, shadow;
} pieces;
Probe new_wrestler("CREATE_TEMP_WRESTLER: process"), new_piece("CREATE_TEMP_WRESTLER: body piece"),
    spare_slot("SORT_OUT_WRESTLER_NUM: skip spare");

int roster_number(gsp_t *c)
{
    c->r[A11] = c->r[A4] & 0xff;
    if (!gsp_sub(c, c->r[A11], 7, 0)) {
        hit(spare_slot);
        c->r[A11] = gsp_add(c, c->r[A11], 1, 0);
    }
    return returns(c);
}

int create_temp_wrestler(gsp_t *c)
{
    hit(new_wrestler);
    auto &r = c->r;
    const auto player = r[A13];
    wr_word(c, player + eq::plyr::PLYR_TYPE, r[A8]);
    wr_word(c, player + eq::plyr::PLYR_SIDE, r[A9]);
    wr_word(c, player + eq::plyr::PLYRNUM, r[A10]);
    wr_word(c, player + eq::plyr::WRESTLERNUM, r[A11]);
    wr_word(c, player + eq::plyr::OBJ_PRIORITY, 112);
    if (!call(c, pieces.set_ptr, {{A1, r[A10]}})) return 1;

    r[A0] = rd_long(c, pieces.objects + 32 * r[A10]);
    wr_long(c, player + eq::plyr::OBJ_BASE, r[A0]);
    r[A10] = r[A0] + 32 * eq::game::MAX_PIECES;
    r[A1] = 0;
    r[A2] = pieces.first_image;
    r[A3] = 0x1000u | 110u;
    r[A4] = eq::sys::DMAWNZ | eq::display::M_3D;
    wr_word(c, player + eq::plyr::OBJ_CONTROL, r[A4]);
    r[A5] = eq::game::CLSPLYR | eq::game::TYPPLYR;
    r[A6] = r[A7] = 0;
    const auto wrestler = rd_word(c, player + eq::plyr::WRESTLERNUM);
    const auto palette = rd_long(c, pieces.palettes + 32 * wrestler);
    // BEGINOBJP reads the palette from B0. Each PUSH B0 adds a slot while it allocates a body sprite.
    for (r[A9] = eq::game::MAX_PIECES; r[A9]; --r[A9]) {
        if (!call(c, pieces.begin_obj, {{B0, palette}}, 2)) return 1; // TODO(objects): call -> C++
        hit(new_piece);
        r[A10] -= 32;
        wr_long(c, r[A10], r[A8]); // Reverse sprite priority; the shadow occupies the first slot.
    }
    if (!call(c, pieces.begin_obj, {{B0, palette}})) return 1; // TODO(objects): call -> C++
    wr_long(c, player + eq::plyr::ATTIMG_IMG, r[A8]);
    wr_long(c, player + eq::plyr::ATTIMG_CUR_FRAME, 0);
    wr_long(c, player + eq::plyr::ATTIMG_LAST_FRAME, 0);
    wr_word(c, player + eq::plyr::OBJ_PAL, rd_word(c, r[A8] + eq::display::OPAL));
    if (!call(c, pieces.get_palette, {{A0, pieces.shadow}})) return 1;
    r[A8] = rd_long(c, rd_long(c, player + eq::plyr::OBJ_BASE));
    wr_word(c, r[A8] + eq::display::OPAL, r[A0]);
    wr_word(c, player + eq::plyr::GROUND_Y, 0);
    wr_word(c, player + eq::plyr::INRING, 0);
    wr_long(c, player + eq::plyr::OBJ_XVEL, 0);
    wr_long(c, player + eq::plyr::OBJ_YVEL, 0);
    wr_long(c, player + eq::plyr::OBJ_ZVEL, 0);
    const auto slot = rd_word(c, player + eq::plyr::PLYRNUM);
    if (!slot) return place_wrestler<Role::Runner>(c);
    if (static_cast<int32_t>(slot) >= 4) return place_wrestler<Role::Defeated>(c);
    return place_wrestler<Role::Waiting>(c);
}

}  // namespace

int finish_ladder_scroll(gsp_t *c)
{
    hit(cleanup);
    if (!call(c, progress.delete_icon)) return 1;
    c->pc = rd_long(c, c->r[A12]); // RETP to the parent of PUT_UP_PROGRESS.
    c->r[A12] += 32;
    c->r[A7] = progress.after_scroll;
    return 1;
}

bool register_ladder_scroll(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    pieces = {s("set_process_ptr"), s("obj_look"), s("D2ST2B03"), s("__blk462#wrestler_pal"),
              s("BEGINOBJP"), s("pal_getf"), s("shadow_p")};
    lineup = {{s("PRCLSP")}, s("PCNT"), s("NUM_OPPS"), s("NUM_OLD_OPPS"), s("WHICH_ZPOS_TABLE"),
              s("WHICH_ZPOS_TABLE_D"), s("waiting_addr"), s("dead_addr"), s("PROGRESS::__blk462.loop.wake"),
              s("PROGRESS::__blk462.loop1.wake"), s("PROGRESS::__blk462.loop2.wake")};
    ladder = {s("WORLDTLX"), s("TEMP_SPEED"), s("process_ptrs"), s("standing_addr"), s("start_them_doing_stuff"),
              s("get_all_buttons_cur2")};
    progress = {s("BGND_UD1"), s("SET_IMAGE_AND_FLASH"), s("SET_SCROLL_SPEED"), s("PRCSLP"), s("clever_addr"),
                s("taunting_addr"), s("WHICH_MUSIC"), s("del_progress_icon"), s("no_other_players")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("SORT_OUT_WRESTLER_NUM"), roster_number, "SORT_OUT_WRESTLER_NUM"},
        {s("CREATE_TEMP_WRESTLER"), create_temp_wrestler, "CREATE_TEMP_WRESTLER"},
        {s("RUNNING_MAN"), place_wrestler<Role::Runner>, "RUNNING_MAN"},
        {s("DEAD_BODIES"), place_wrestler<Role::Defeated>, "DEAD_BODIES"},
        {lineup.runner_wake, wrestler_frame<Role::Runner>, "running wrestler: wake"},
        {lineup.waiting_wake, wrestler_frame<Role::Waiting>, "waiting wrestler: wake"},
        {lineup.defeated_wake, wrestler_frame<Role::Defeated>, "defeated wrestler: wake"},
        {ladder.start_pair, [](gsp_t *c) { return start_pair(c) ? returns(c) : 1; }, "start_them_doing_stuff"},
        {s("SET_SCROLL_SPEED"), set_scroll_speed, "SET_SCROLL_SPEED"},
        {s("MOVE_PROGRESS"), move_progress, "MOVE_PROGRESS"}, {kBackgroundReady, update_images<true>, "MOVE_PROGRESS: images"},
        {kMovingImage, poll_buttons<true>, "MOVE_PROGRESS: poll"}, {kMovingButtons, moving_buttons, "MOVE_PROGRESS: buttons"},
        {kAfterSpeed, sleep_moving, "MOVE_PROGRESS: sleep"}, {kMovingWake, moving_wake, "MOVE_PROGRESS: wake"},
        {kSecondOpponent, animate_opponent<2>, "MOVE_PROGRESS: second opponent"},
        {kThirdOpponent, animate_opponent<3>, "MOVE_PROGRESS: third opponent"},
        {progress.no_others, begin_still, "no_other_players"}, {s("STILL_PROGRESS"), sleep_still, "STILL_PROGRESS"},
        {kStillWake, update_images<false>, "STILL_PROGRESS: images"}, {kStillImage, poll_buttons<false>, "STILL_PROGRESS: poll"},
        {kStillButtons, still_buttons, "STILL_PROGRESS: buttons"}, {kAfterTaunt, after_taunt, "STILL_PROGRESS: after taunt"},
        {s("NO_START_TAUNTS"), next_still_tick, "NO_START_TAUNTS"}, {s("EXIT_PROGRESS"), close_ladder_from_scroll, "EXIT_PROGRESS"}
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
}  // namespace wwf::game

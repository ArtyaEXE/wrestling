// PROGRESS.ASM: the ladder's horizontal scroll and wrestler animations.
#include "game/fighter_motion.h"
#include "game/match_flow.h"
#include "game/award_icons.h"
#include "game/progress_ladder.h"
#include "game/round_reset.h"
#include "game/background.h"
#include "game/palette.h"
#include "game/held_controls.h"
#include "game/game.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t x, temp_speed, processes, standing, start_pair;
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
    const uint32_t wrestler = fighter_word(c, r[A13], FighterWord::character);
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

bool set_scroll_speed(gsp_t *c)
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
        r[A13] = wrestler_at_slot(c, ladder.processes);
        r[A2] = ladder.standing;
        bool ok;
        {
            const Frame saved_process(c), pair_call(c); // PUSH A13, CALLR start_them_doing_stuff
            ok = start_pair(c);
        }
        r[A13] = scrolling_process;
        if (!ok) return false;
    } else {
        hit(cruising);
    }

    r[A5] = r[A9];
    poll_held_controls(c);
    if (r[A0]) {
        hit(button_down);
        r[A5] <<= 1;
        --r[A8];
    }
    r[A4] = gsp_add(c, rd_long(c, ladder.x), r[A5], 0);
    wr_long(c, ladder.x, r[A4]);
    return true;
}
struct {
    uint32_t sleep, clever, taunt, after_scroll, moving_wake, still_wake;
} progress;
Probe moving("progress screen: scrolling tick"), idle_tick("progress screen: still tick"),
    cleanup("progress screen: remove icons after closing"),
    skip("progress screen: button exit"), taunt("progress screen: taunt"), opponent("progress screen: opponent animation");

// The image update can use A8 and A9. PUT_UP_PROGRESS keeps its own counters across the call.
bool update_and_poll(gsp_t *c, bool scrolling)
{
    const uint32_t ticks = c->r[A8], speed = c->r[A9];
    {
        const Frame frame(c);
        if (!update_ladder_images(c)) return false;
    }
    c->r[A8] = ticks;
    if (scrolling) c->r[A9] = speed;
    poll_held_controls(c);
    return true;
}

int move_progress(gsp_t *c)
{
    hit(moving);
    if (!call_cpp<update_main_background>(c) || !update_and_poll(c, true)) return 1;
    if (c->r[A0]) {
        hit(skip);
        return close_ladder_from_scroll(c);
    }
    {
        const Frame frame(c);
        if (!set_scroll_speed(c)) return 1;
    }
    return sleep(c, progress.sleep, 1, progress.moving_wake);
}

int sleep_still(gsp_t *c)
{
    hit(idle_tick);
    return sleep(c, progress.sleep, 1, progress.still_wake);
}

int moving_wake(gsp_t *c)
{
    if (static_cast<int32_t>(--c->r[A8]) >= 0) return move_progress(c);
    const auto parent = c->r[A13];
    {
        const Frame saved_process(c); // The original keeps A13 on the system stack around all three calls.
        for (unsigned slot = 1; slot <= 3; ++slot) {
            c->r[A13] = wrestler_at_slot(c, ladder.processes + slot * 32);
            if (slot > 1 && !c->r[A13]) break;
            hit(opponent);
            c->r[A2] = progress.clever;
            const Frame frame(c);
            if (!start_pair(c)) return 1;
        }
    }
    c->r[A13] = parent;
    c->r[A8] = 90;
    return sleep_still(c);
}

int still_wake(gsp_t *c)
{
    if (!update_and_poll(c, false)) return 1;
    if (c->r[A0]) {
        hit(skip);
        return close_ladder_from_scroll(c);
    }
    if (c->r[A8] == 80) {
        hit(taunt);
        const auto parent = c->r[A13];
        c->r[A13] = wrestler_at_slot(c, ladder.processes);
        c->r[A2] = progress.taunt;
        const Frame saved_process(c), frame(c);
        if (!start_pair(c)) return 1;
        c->r[A13] = parent;
    }
    return static_cast<int32_t>(--c->r[A8]) < 0 ? close_ladder_from_scroll(c) : sleep_still(c);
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
        poll_held_controls(c);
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
    set_fighter_word(c, player, FighterWord::facing, facing);
    set_fighter_word(c, player, FighterWord::next_facing, facing);
    if constexpr (R == Role::Runner) {
        hit(runner_pos);
        c->r[A2] = ladder.standing;
    } else {
        constexpr bool dead = R == Role::Defeated;
        hit(dead ? defeated_pos : waiting_pos);
        if (dead) wr_word(c, player + eq::plyr::STARS_FLAG, 0);
        const auto table = dead ? lineup.old_positions : lineup.positions;
        const auto count = rd_word(c, dead ? lineup.old_opps : lineup.num_opps);
        const auto slot = fighter_word(c, player, FighterWord::roster_slot) - (dead ? 4 : 1);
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
    uint32_t objects, first_image, palettes, shadow;
} pieces;
Probe new_wrestler("CREATE_TEMP_WRESTLER: process"), new_piece("CREATE_TEMP_WRESTLER: body piece"),
    spare_slot("SORT_OUT_WRESTLER_NUM: skip spare");

} // namespace

void choose_lineup_wrestler(gsp_t *c)
{
    c->r[A11] = c->r[A4] & 0xff;
    if (!gsp_sub(c, c->r[A11], 7, 0)) {
        hit(spare_slot);
        c->r[A11] = gsp_add(c, c->r[A11], 1, 0);
    }
}

namespace {
int create_temp_wrestler(gsp_t *c)
{
    hit(new_wrestler);
    auto &r = c->r;
    const auto player = r[A13];
    set_fighter_word(c, player, FighterWord::control_type, r[A8]);
    set_fighter_word(c, player, FighterWord::team, r[A9]);
    set_fighter_word(c, player, FighterWord::roster_slot, r[A10]);
    set_fighter_word(c, player, FighterWord::character, r[A11]);
    wr_word(c, player + eq::plyr::OBJ_PRIORITY, 112);
    if (!call_cpp<set_current_player_pointer>(c, {{A1, r[A10]}})) return 1;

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
    const auto wrestler = fighter_word(c, player, FighterWord::character);
    const auto palette = rd_long(c, pieces.palettes + 32 * wrestler);
    // BEGINOBJP reads the palette from B0. Each PUSH B0 adds a slot while it allocates a body sprite.
    for (r[A9] = eq::game::MAX_PIECES; r[A9]; --r[A9]) {
        if (!call_cpp<begin_palette_object>(c, {{B0, palette}}, 2)) return 1;
        hit(new_piece);
        r[A10] -= 32;
        wr_long(c, r[A10], r[A8]); // Reverse sprite priority; the shadow occupies the first slot.
    }
    if (!call_cpp<begin_palette_object>(c, {{B0, palette}})) return 1;
    wr_long(c, player + eq::plyr::ATTIMG_IMG, r[A8]);
    wr_long(c, player + eq::plyr::ATTIMG_CUR_FRAME, 0);
    wr_long(c, player + eq::plyr::ATTIMG_LAST_FRAME, 0);
    wr_word(c, player + eq::plyr::OBJ_PAL, rd_word(c, r[A8] + eq::display::OPAL));
    const auto shadow_color = load_palette_color(c, pieces.shadow);
    r[A8] = rd_long(c, rd_long(c, player + eq::plyr::OBJ_BASE));
    wr_word(c, r[A8] + eq::display::OPAL, shadow_color);
    set_fighter_word(c, player, FighterWord::ground_height, 0);
    set_fighter_word(c, player, FighterWord::ring_level, 0);
    wr_long(c, player + eq::plyr::OBJ_XVEL, 0);
    wr_long(c, player + eq::plyr::OBJ_YVEL, 0);
    wr_long(c, player + eq::plyr::OBJ_ZVEL, 0);
    const auto slot = fighter_word(c, player, FighterWord::roster_slot);
    if (!slot) return place_wrestler<Role::Runner>(c);
    if (static_cast<int32_t>(slot) >= 4) return place_wrestler<Role::Defeated>(c);
    return place_wrestler<Role::Waiting>(c);
}

}  // namespace

bool start_ladder_animation(gsp_t *c) { return start_pair(c); }
int start_ladder_scroll(gsp_t *c) { return move_progress(c); }

int finish_ladder_scroll(gsp_t *c)
{
    hit(cleanup);
    if (!call_cpp<remove_progress_icons>(c)) return 1;
    c->pc = rd_long(c, c->r[A12]); // RETP to the parent of PUT_UP_PROGRESS.
    c->r[A12] += 32;
    c->r[A7] = progress.after_scroll;
    return resume_game_flow(c);
}

bool register_ladder_scroll(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_background_scene(s);
    bind_bonus_icons(s);
    bind_palette_allocation(s);
    bind_held_controls(s);
    bind_object_lists(s);
    bind_round_reset(s);
    pieces = { s("obj_look"), s("D2ST2B03"), s("__blk462#wrestler_pal"),
              s("shadow_p")};
    lineup = {{s("PRCLSP")}, s("PCNT"), s("NUM_OPPS"), s("NUM_OLD_OPPS"), s("WHICH_ZPOS_TABLE"),
              s("WHICH_ZPOS_TABLE_D"), s("waiting_addr"), s("dead_addr"), s("PROGRESS::__blk462.loop.wake"),
              s("PROGRESS::__blk462.loop1.wake"), s("PROGRESS::__blk462.loop2.wake")};
    ladder = {s("WORLDTLX"), s("TEMP_SPEED"), s("process_ptrs"), s("standing_addr"), s("start_them_doing_stuff")};
    progress = {s("PRCSLP"), s("clever_addr"), s("taunting_addr"), s("WHICH_MUSIC"),
                s("PROGRESS::MOVE_PROGRESS.wake"), s("PROGRESS::STILL_PROGRESS.wake")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("SORT_OUT_WRESTLER_NUM"), [](gsp_t *c){ choose_lineup_wrestler(c); return returns(c); }, "SORT_OUT_WRESTLER_NUM"},
        {s("CREATE_TEMP_WRESTLER"), create_temp_wrestler, "CREATE_TEMP_WRESTLER"},
        {s("RUNNING_MAN"), place_wrestler<Role::Runner>, "RUNNING_MAN"},
        {s("DEAD_BODIES"), place_wrestler<Role::Defeated>, "DEAD_BODIES"},
        {lineup.runner_wake, wrestler_frame<Role::Runner>, "running wrestler: wake"},
        {lineup.waiting_wake, wrestler_frame<Role::Waiting>, "waiting wrestler: wake"},
        {lineup.defeated_wake, wrestler_frame<Role::Defeated>, "defeated wrestler: wake"},
        {ladder.start_pair, [](gsp_t *c) { return start_pair(c) ? returns(c) : 1; }, "start_them_doing_stuff"},
        {s("SET_SCROLL_SPEED"), [](gsp_t *c) { return set_scroll_speed(c) ? returns(c) : 1; }, "SET_SCROLL_SPEED"},
        {s("MOVE_PROGRESS"), move_progress, "MOVE_PROGRESS"},
        {progress.moving_wake, moving_wake, "MOVE_PROGRESS: wake"},
        {s("STILL_PROGRESS"), sleep_still, "STILL_PROGRESS"},
        {progress.still_wake, still_wake, "STILL_PROGRESS: wake"},
        {s("EXIT_PROGRESS"), close_ladder_from_scroll, "EXIT_PROGRESS"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game

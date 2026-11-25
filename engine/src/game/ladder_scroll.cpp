// PROGRESS.ASM: the ladder's horizontal scroll and wrestler animations.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t x, temp_speed, processes, standing, start_pair, legs, torso, buttons;
} ladder;
constexpr uint32_t kAfterLegs = 0xff9bc9d0u, kAfterTorso = 0xff9bca20u,
                   kAfterStanding = 0xff9bb1d0u, kAfterButtons = 0xff9bb220u;
using native::hit;
using native::Probe;
Probe anim_pair("start_them_doing_stuff"), slowing("SET_SCROLL_SPEED: slowing down"),
    cruising("SET_SCROLL_SPEED: cruising"), button_down("SET_SCROLL_SPEED: button down");

int start_pair(gsp_t *c)
{
    hit(anim_pair);
    auto &r = c->r;
    gsp_st(c, r[A13] + eq::plyr::ANI_SPEED, 0, 0x100);
    const uint32_t wrestler = rd_word(c, r[A13] + eq::plyr::WRESTLERNUM);
    r[A1] = gsp_add(c, wrestler << 6, r[A2], 0);
    r[A0] = native::mov_ld(c, r[A1], 1);
    r[A1] += c->fs[1];
    native::push_l(c, r[A1]);  // The first animation call can overwrite the cursor to the torso script.
    return native::call_original(c, ladder.legs, kAfterLegs);
}

int start_torso(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = native::pop_l(c);
    r[A0] = native::mov_ld(c, r[A1], 1);
    r[A1] += c->fs[1];
    return native::call_original(c, ladder.torso, kAfterTorso);
}

int read_scroll_buttons(gsp_t *c)
{
    c->r[A5] = native::mov(c, c->r[A9]);
    return native::call_original(c, ladder.buttons, kAfterButtons);
}

int restore_process(gsp_t *c)
{
    c->r[A13] = native::pop_l(c);
    return read_scroll_buttons(c);
}

int set_scroll_speed(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t ticks = r[A8];
    r[A0] = ticks;
    gsp_sub(c, ticks, 16, 0);
    if (native::is_gt(c)) {
        hit(cruising);
        return read_scroll_buttons(c);
    }

    hit(slowing);
    const uint32_t magnitude = static_cast<int32_t>(ticks) < 0 ? 0u - ticks : ticks;
    const uint32_t half_pixels = (16u - magnitude) >> 2;
    r[A9] = gsp_sub(c, 4u << 16, half_pixels << 15, 0);
    r[A0] = 0;
    gsp_st(c, ladder.temp_speed, 1, 0);
    native::push_l(c, r[A13]);
    r[A13] = gsp_ld(c, ladder.processes, 1);
    r[A2] = native::mov(c, ladder.standing);
    return native::call_original(c, ladder.start_pair, kAfterStanding);
}

int scroll_after_buttons(gsp_t *c)
{
    auto &r = c->r;
    if (!c->z) {
        hit(button_down);
        r[A5] <<= 1;
        --r[A8];
    }
    r[A4] = gsp_add(c, gsp_ld(c, ladder.x, 1), r[A5], 0);
    gsp_st(c, ladder.x, 1, r[A4]);
    return returns(c);
}
// The ladder saves its counters on the process stack (A12) across image updates.
struct {
    uint32_t bg, image, speed, sleep, clever, taunt, close, delete_icon, no_others;
} progress;
constexpr uint32_t kBackgroundReady = 0xff9ba1b0u, kMovingImage = 0xff9ba1f0u, kMovingButtons = 0xff9ba240u,
                   kAfterSpeed = 0xff9ba270u, kMovingWake = 0xff9ba2b0u, kSecondOpponent = 0xff9ba360u,
                   kThirdOpponent = 0xff9ba3f0u, kStillWake = 0xff9ba4f0u, kStillImage = 0xff9ba520u,
                   kStillButtons = 0xff9ba560u, kAfterTaunt = 0xff9ba630u, kAfterClose = 0xff9ba6d0u,
                   kAfterDelete = 0xff9ba700u;
Probe moving("progress screen: scrolling tick"), idle_tick("progress screen: still tick"),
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

int exit_progress(gsp_t *c)
{
    c->r[A7] = gsp_add(c, kAfterClose - 0x60, 0x60, 0);  // JSRP CLOSE_PROGRESS_SCREEN
    process_push(c, c->r[A7]);
    c->pc = progress.close;
    return 1;
}

int delete_icon(gsp_t *c)
{
    return native::call_original(c, progress.delete_icon, kAfterDelete);
}

int return_from_progress(gsp_t *c)
{
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = kAfterDelete + 48;  // PC after RETP's EXGPC.
    return 1;
}

int moving_buttons(gsp_t *c)
{
    if (c->z) return native::call_original(c, progress.speed, kAfterSpeed);
    hit(skip);
    return exit_progress(c);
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
    return c->n ? exit_progress(c) : sleep_still(c);
}

int still_buttons(gsp_t *c)
{
    if (!c->z) {
        hit(skip);
        return exit_progress(c);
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

struct {
    uint32_t move, animate, loop_sleep, counter, num_opps, old_opps, positions, old_positions, waiting, defeated;
} lineup;
constexpr uint32_t kWaitingTick = 0xff9bbc40u, kDefeatedTick = 0xff9bc390u, kRunnerTick = 0xff9bc650u,
                   kWaitingAnim = 0xff9bbbf0u, kDefeatedAnim = 0xff9bc340u, kRunnerAnim = 0xff9bc4e0u,
                   kWaitingMoved = 0xff9bbc70u, kWaitingAnimated = 0xff9bbca0u, kDefeatedAnimated = 0xff9bc3c0u,
                   kRunnerButtons = 0xff9bc6b0u, kRunnerMoved = 0xff9bc720u, kRunnerAnimated = 0xff9bc750u;
Probe wrestler_tick("get ready screen: a wrestler tick"), waiting_pos("pregame wrestler: waiting opponent"),
    defeated_pos("pregame wrestler: defeated opponent"), runner_pos("pregame wrestler: runner");

template<bool Defeated>
int place_opponent(gsp_t *c)
{
    auto &r = c->r;
    hit(Defeated ? defeated_pos : waiting_pos);
    const auto player = r[A13];
    gsp_st(c, player + eq::plyr::FACING_DIR, 0, 8);
    gsp_st(c, player + eq::plyr::NEW_FACING_DIR, 0, 8);
    if (Defeated) gsp_st(c, player + eq::plyr::STARS_FLAG, 0, 0);
    const uint32_t count = rd_word(c, Defeated ? lineup.old_opps : lineup.num_opps);
    const uint32_t slot = rd_word(c, player + eq::plyr::PLYRNUM) - (Defeated ? 4u : 1u);
    const auto table = Defeated ? lineup.old_positions : lineup.positions;
    const auto row = gsp_ld(c, table + (count - 1) * 32, 1);
    r[A1] = gsp_add(c, slot << 6, row, 0);
    gsp_st(c, player + eq::plyr::OBJ_ZPOS, 1, gsp_ld(c, r[A1], 1));
    r[A0] = gsp_ld(c, r[A1] + 32, 1);
    if (!Defeated) r[A0] = gsp_add(c, r[A0], 375u << 16, 0);
    gsp_st(c, player + eq::plyr::OBJ_XPOS, 1, r[A0]);
    gsp_st(c, player + eq::plyr::OBJ_YPOS, 1, 100);
    if (!Defeated) r[A0] = 100;
    r[A2] = native::mov(c, Defeated ? lineup.defeated : lineup.waiting);
    return native::call_original(c, ladder.start_pair, Defeated ? kDefeatedAnim : kWaitingAnim);
}

int place_runner(gsp_t *c)
{
    hit(runner_pos);
    c->r[A0] = 4;
    gsp_st(c, c->r[A13] + eq::plyr::FACING_DIR, 0, 4);
    gsp_st(c, c->r[A13] + eq::plyr::NEW_FACING_DIR, 0, 4);
    c->r[A2] = native::mov(c, ladder.standing);
    return native::call_original(c, ladder.start_pair, kRunnerAnim);
}

template<uint32_t Tick>
int wrestler_frame(gsp_t *c)
{
    hit(wrestler_tick);
    if constexpr (Tick == kWaitingTick) return native::call_original(c, lineup.move, kWaitingMoved);
    if constexpr (Tick == kDefeatedTick) return native::call_original(c, lineup.animate, kDefeatedAnimated);
    c->r[A3] = native::mov_ld(c, ladder.temp_speed, 1);
    return native::call_original(c, ladder.buttons, kRunnerButtons);
}

template<uint32_t Tick>
int begin_lineup(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, lineup.counter, 0);
    gsp_st(c, c->r[A13] + eq::plyr::FOOT_PCNT, 0, c->r[A14]);
    if constexpr (Tick == kRunnerTick) {
        gsp_st(c, c->r[A13] + eq::plyr::OBJ_YPOS, 1, 100);
        gsp_st(c, c->r[A13] + eq::plyr::OBJ_ZPOS, 1, 0x470u << 16);
        gsp_st(c, c->r[A13] + eq::plyr::OBJ_XPOS, 1, 140u << 16);
        c->r[A0] = 0;
        gsp_st(c, ladder.temp_speed, 1, 0);
    }
    return wrestler_frame<Tick>(c);
}

int run_at_speed(gsp_t *c)
{
    gsp_st(c, c->r[A13] + eq::plyr::OBJ_XVEL, 1, c->r[A3]);
    return native::call_original(c, lineup.move, kRunnerMoved);
}

int runner_buttons(gsp_t *c)
{
    if (!c->z) c->r[A3] = gsp_sll(c, c->r[A3], 1);
    return run_at_speed(c);
}

template<uint32_t After>
int animate_moved_wrestler(gsp_t *c)
{
    return native::call_original(c, lineup.animate, After);
}

template<uint32_t Tick>
int next_wrestler_frame(gsp_t *c)
{
    c->r[A0] = 1;
    c->r[A7] = native::mov(c, Tick);
    c->pc = lineup.loop_sleep;
    return 1;
}

struct {
    uint32_t set_ptr, objects, first_image, palettes, begin_obj, get_palette, shadow;
} pieces;
constexpr uint32_t kProcessSet = 0xff9bb430u, kPieceCreated = 0xff9bb6a0u, kAttachmentCreated = 0xff9bb700u,
                   kShadowAllocated = 0xff9bb810u;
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
    gsp_st(c, player + eq::plyr::PLYR_TYPE, 0, r[A8]);
    gsp_st(c, player + eq::plyr::PLYR_SIDE, 0, r[A9]);
    gsp_st(c, player + eq::plyr::PLYRNUM, 0, r[A10]);
    gsp_st(c, player + eq::plyr::WRESTLERNUM, 0, r[A11]);
    r[A0] = 112;
    gsp_st(c, player + eq::plyr::OBJ_PRIORITY, 0, r[A0]);
    r[A1] = native::mov(c, r[A10]);
    return native::call_original(c, pieces.set_ptr, kProcessSet);
}

int allocate_piece(gsp_t *c)
{
    native::push_l(c, c->r[B0]);
    return native::call_original(c, pieces.begin_obj, kPieceCreated);
}

int prepare_pieces(gsp_t *c)
{
    auto &r = c->r;
    const auto player = r[A13];
    r[A0] = gsp_ld(c, pieces.objects + (r[A10] << 5), 1);
    gsp_st(c, player + eq::plyr::OBJ_BASE, 1, r[A0]);
    r[A10] = r[A0] + 32 * eq::game::MAX_PIECES;
    r[A1] = 0;
    r[A2] = pieces.first_image;
    r[A3] = 0x1000u | 110u;
    r[A4] = eq::sys::DMAWNZ | eq::display::M_3D;
    gsp_st(c, player + eq::plyr::OBJ_CONTROL, 0, r[A4]);
    r[A5] = eq::game::CLSPLYR | eq::game::TYPPLYR;
    r[A6] = r[A7] = 0;
    r[A9] = eq::game::MAX_PIECES;
    const auto wrestler = rd_word(c, player + eq::plyr::WRESTLERNUM);
    const auto entry = gsp_add(c, wrestler << 5, pieces.palettes, 0);
    r[B0] = native::mov_ld(c, entry, 1);
    return allocate_piece(c);
}

int save_piece(gsp_t *c)
{
    hit(new_piece);
    auto &r = c->r;
    r[B0] = native::pop_l(c);
    // Reverse allocation order sets sprite priority. The shadow is the first pointer in this array.
    r[A10] -= c->fs[1];
    gsp_st(c, r[A10], 1, r[A8]);
    if (--r[A9]) return allocate_piece(c);
    return native::call_original(c, pieces.begin_obj, kAttachmentCreated);
}

int setup_attachment(gsp_t *c)
{
    auto &r = c->r;
    const auto player = r[A13];
    gsp_st(c, player + eq::plyr::ATTIMG_IMG, 1, r[A8]);
    gsp_st(c, player + eq::plyr::ATTIMG_CUR_FRAME, 1, 0);
    gsp_st(c, player + eq::plyr::ATTIMG_LAST_FRAME, 1, 0);
    gsp_st(c, player + eq::plyr::OBJ_PAL, 0, rd_word(c, r[A8] + eq::display::OPAL));
    r[A0] = native::mov(c, pieces.shadow);
    return native::call_original(c, pieces.get_palette, kShadowAllocated);
}

int setup_shadow(gsp_t *c)
{
    auto &r = c->r;
    const auto player = r[A13];
    r[A8] = gsp_ld(c, gsp_ld(c, player + eq::plyr::OBJ_BASE, 1), 1);
    gsp_st(c, r[A8] + eq::display::OPAL, 0, r[A0]);
    gsp_st(c, player + eq::plyr::GROUND_Y, 0, 0);
    gsp_st(c, player + eq::plyr::INRING, 0, 0);
    gsp_st(c, player + eq::plyr::OBJ_XVEL, 1, 0);
    gsp_st(c, player + eq::plyr::OBJ_YVEL, 1, 0);
    gsp_st(c, player + eq::plyr::OBJ_ZVEL, 1, 0);
    r[A0] = native::mov_ld(c, player + eq::plyr::PLYRNUM, 0);
    if (!r[A0]) return place_runner(c);
    gsp_sub(c, r[A0], 4, 0);
    return native::is_ge(c) ? place_opponent<true>(c) : place_opponent<false>(c);
}

}  // namespace

bool register_ladder_scroll(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    pieces = {s("set_process_ptr"), s("obj_look"), s("D2ST2B03"), s("__blk462#wrestler_pal"),
              s("BEGINOBJP"), s("pal_getf"), s("shadow_p")};
    lineup = {s("wrestler_veladd"), s("animate_wrestler"), s("PRCLSP"), s("PCNT"), s("NUM_OPPS"),
              s("NUM_OLD_OPPS"), s("WHICH_ZPOS_TABLE"), s("WHICH_ZPOS_TABLE_D"), s("waiting_addr"), s("dead_addr")};
    ladder = {s("WORLDTLX"), s("TEMP_SPEED"), s("process_ptrs"), s("standing_addr"), s("start_them_doing_stuff"),
              s("change_anim1a"), s("change_anim2a"), s("get_all_buttons_cur2")};
    progress = {s("BGND_UD1"), s("SET_IMAGE_AND_FLASH"), s("SET_SCROLL_SPEED"), s("PRCSLP"), s("clever_addr"),
                s("taunting_addr"), s("CLOSE_PROGRESS_SCREEN"), s("del_progress_icon"), s("no_other_players")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("SORT_OUT_WRESTLER_NUM"), roster_number, "SORT_OUT_WRESTLER_NUM"},
        {s("CREATE_TEMP_WRESTLER"), create_temp_wrestler, "CREATE_TEMP_WRESTLER"},
        {kProcessSet, prepare_pieces, "CREATE_TEMP_WRESTLER: prepare objects"},
        {kPieceCreated, save_piece, "CREATE_TEMP_WRESTLER: save body piece"},
        {kAttachmentCreated, setup_attachment, "CREATE_TEMP_WRESTLER: attachment"},
        {kShadowAllocated, setup_shadow, "CREATE_TEMP_WRESTLER: shadow"},
        {0xff9bb990u, place_opponent<false>, "CREATE_TEMP_WRESTLER: waiting"}, {s("DEAD_BODIES"), place_opponent<true>, "DEAD_BODIES"},
        {s("RUNNING_MAN"), place_runner, "RUNNING_MAN"}, {kWaitingAnim, begin_lineup<kWaitingTick>, "waiting wrestler: reset foot timer"},
        {kDefeatedAnim, begin_lineup<kDefeatedTick>, "defeated wrestler: reset foot timer"},
        {kRunnerAnim, begin_lineup<kRunnerTick>, "running wrestler: initial position"},
        {kWaitingTick, wrestler_frame<kWaitingTick>, "waiting wrestler: move"},
        {kWaitingMoved, animate_moved_wrestler<kWaitingAnimated>, "waiting wrestler: animate"},
        {kWaitingAnimated, next_wrestler_frame<kWaitingTick>, "waiting wrestler: sleep"},
        {kDefeatedTick, wrestler_frame<kDefeatedTick>, "defeated wrestler: animate"},
        {kDefeatedAnimated, next_wrestler_frame<kDefeatedTick>, "defeated wrestler: sleep"},
        {kRunnerTick, wrestler_frame<kRunnerTick>, "running wrestler: check buttons"},
        {kRunnerButtons, runner_buttons, "running wrestler: buttons"}, {0xff9bc6d0u, run_at_speed, "running wrestler: move"},
        {kRunnerMoved, animate_moved_wrestler<kRunnerAnimated>, "running wrestler: animate"},
        {kRunnerAnimated, next_wrestler_frame<kRunnerTick>, "running wrestler: sleep"},
        {ladder.start_pair, start_pair, "start_them_doing_stuff"}, {kAfterLegs, start_torso, "start_them: torso"},
        {s("SET_SCROLL_SPEED"), set_scroll_speed, "SET_SCROLL_SPEED"},
        {kAfterStanding, restore_process, "SET_SCROLL_SPEED: restore process"},
        {kAfterButtons, scroll_after_buttons, "SET_SCROLL_SPEED: buttons"},
        {s("MOVE_PROGRESS"), move_progress, "MOVE_PROGRESS"}, {kBackgroundReady, update_images<true>, "MOVE_PROGRESS: images"},
        {kMovingImage, poll_buttons<true>, "MOVE_PROGRESS: poll"}, {kMovingButtons, moving_buttons, "MOVE_PROGRESS: buttons"},
        {kAfterSpeed, sleep_moving, "MOVE_PROGRESS: sleep"}, {kMovingWake, moving_wake, "MOVE_PROGRESS: wake"},
        {kSecondOpponent, animate_opponent<2>, "MOVE_PROGRESS: second opponent"},
        {kThirdOpponent, animate_opponent<3>, "MOVE_PROGRESS: third opponent"},
        {progress.no_others, begin_still, "no_other_players"}, {s("STILL_PROGRESS"), sleep_still, "STILL_PROGRESS"},
        {kStillWake, update_images<false>, "STILL_PROGRESS: images"}, {kStillImage, poll_buttons<false>, "STILL_PROGRESS: poll"},
        {kStillButtons, still_buttons, "STILL_PROGRESS: buttons"}, {kAfterTaunt, after_taunt, "STILL_PROGRESS: after taunt"},
        {s("NO_START_TAUNTS"), next_still_tick, "NO_START_TAUNTS"}, {s("EXIT_PROGRESS"), exit_progress, "EXIT_PROGRESS"},
        {kAfterClose, delete_icon, "EXIT_PROGRESS: delete icon"}, {kAfterDelete, return_from_progress, "EXIT_PROGRESS: return"}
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

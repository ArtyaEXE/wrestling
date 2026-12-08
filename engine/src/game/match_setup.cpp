// WRESTLE.ASM: create the match, cue the introduction and open the ring.
#include "game/match_flow.h"
#include "game/match_setup.h"
#include "game/private_coop.h"
#include "game/announcer_queue.h"
#include "game/background.h"
#include "game/cmos.h"
#include "game/lifebar.h"
#include "game/ladder_match.h"
#include "game/progress_ladder.h"
#include "game/mproc.h"
#include "game/palette.h"
#include "game/screen_wipe.h"
#include "game/sound_port.h"
#include "game/award_icons.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
struct {
    uint32_t start, sleep, wake_background, wake_voice, wake_meters, open_return;
    uint32_t status, total, pins[2], finish, awards[2], page_flip, halt;
    uint32_t final_lineup, final_ptr, flip_height, ring, backgrounds, message, messages, flash, combo_flash;
    uint32_t crowd, timer, shift, flashes, counter_slot, rumble, counter, rope, rope_slots[4];
    uint32_t reset_words[7], wins_obj, bad_audit, wrestler, getup, current, opponents, index[2];
    uint32_t buddy_checked, buddy, requests[2], rewire, music, over, skirts;
    uint32_t meters, display, sky, images, idle_renderer, renderer, bg_count, announced;
} setup;

bool spawn_wrestler(gsp_t *c, bool with_meter)
{
    return call_cpp<create_special_process>(c, {{A1,G::WMAIN_PID},{A7,setup.wrestler}}) &&
           call_cpp<publish_created_player>(c) && (!with_meter || create(c,G::GETUP_PID,setup.getup));
}

bool selected_wrestler(gsp_t *c, unsigned index, uint32_t type, uint32_t side, uint32_t slot)
{
    auto &r = c->r;
    r[A8] = type;
    r[A9] = side;
    r[A10] = slot;
    r[A11] = rd_word(c,setup.index[index]);
    return spawn_wrestler(c,true);
}

bool opponents(gsp_t *c, bool attract)
{
    auto &r = c->r;
    r[A4] = rd_long(c,rd_long(c,setup.current));
    r[A10] = 2;
    r[A3] = rd_word(c,setup.opponents);
    do {
        { Frame frame(c); choose_lineup_wrestler(c); }
        r[A8] = P::PTYPE_DRONE;
        if (attract) {
            r[A9] = P::PSIDE_PLYR2;
            r[A4] = gsp_srl(c,r[A4],8);
            r[A10] = gsp_add(c,r[A10],1,0);
        } else {
            r[A14] = rd_word(c,setup.status);
            r[A9] = (r[A14] & 1) ? P::PSIDE_PLYR2 : P::PSIDE_PLYR1;
        }
        if (!spawn_wrestler(c,true)) return false;
        if (!attract) {
            r[A4] = gsp_srl(c,r[A4],8);
            r[A10] = gsp_add(c,r[A10],1,0);
        }
    } while (--r[A3]);
    return true;
}

// The private session: three enemies from the arcade queue and one AI teammate on the players' side.
bool create_coop_trios(gsp_t *c)
{
    const auto first = rd_word(c, setup.index[0]), second = rd_word(c, setup.index[1]);
    unsigned lineup[8], next = 0;
    for (unsigned i = 0; i < 8; ++i) lineup[i] = read_raw(c, setup.final_lineup + i * 8, 8);
    const auto playable = [](unsigned id) { return id == 7 ? 8u : id; };
    for (unsigned i = 0; i < 8 && next <= coop_enemy_count; ++i) {
        const auto id = playable(lineup[i]);
        if (id == first || id == second) continue;
        std::swap(lineup[next++], lineup[i]);
    }
    const auto ally = playable(lineup[coop_enemy_count]);
    std::swap(lineup[coop_enemy_count], lineup[7]);  // Face the ally's arcade counterpart last.
    for (unsigned i = 0; i < 8; ++i) write_raw(c, setup.final_lineup + i * 8, 8, lineup[i]);
    const auto packed = (rd_long(c, setup.final_lineup) & 0xffffff) | (coop_enemy_count << 24);
    wr_long(c, rd_long(c, setup.current), packed);
    wr_word(c, setup.opponents, coop_enemy_count);
    wr_long(c, setup.final_ptr, setup.final_lineup + coop_enemy_count * 8);
    if (!opponents(c, false)) return false;
    auto &r = c->r;
    r[A8] = P::PTYPE_DRONE;
    r[A9] = P::PSIDE_PLYR1;
    r[A10] = coop_ally_slot;
    r[A11] = ally;
    return spawn_wrestler(c, true);
}

bool create_teams(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c,setup.status);
    if (!r[A0]) return selected_wrestler(c,0,P::PTYPE_DRONE,P::PSIDE_PLYR1,2) && opponents(c,true);
    if (r[A0] != 3) {
        const unsigned slot = (r[A0] & 1) ? 0 : 1;
        return selected_wrestler(c,slot,P::PTYPE_PLAYER,slot,slot) && opponents(c,false);
    }
    if (!selected_wrestler(c,0,P::PTYPE_PLAYER,P::PSIDE_PLYR1,0)) return false;
    r[A14] = rd_word(c,setup.rumble);
    if (!selected_wrestler(c,1,P::PTYPE_PLAYER,P::PSIDE_PLYR2-r[A14],1)) return false;
    wr_word(c,setup.buddy_checked,1);
    r[A9] = rd_long(c,setup.requests[1]);
    r[A8] = rd_long(c,setup.requests[0]) & r[A9] & G::BUDDY_MODE;
    if (coop_cpu_teammate) r[A8] = 0;  // the private session's teammate replaces the buddy mode
    wr_word(c,setup.buddy,r[A8]);
    if (r[A8]) {
        if (!call_cpp<choose_buddies>(c)) return false;
        save_register(c,r[A0]);
        save_register(c,r[A1]);
        for (unsigned side = 0; side < 2; ++side) {
            r[A8] = P::PTYPE_DRONE;
            r[A9] = side;
            r[A10] = 2+side;
            r[A11] = restore_register(c);
            if (!spawn_wrestler(c,false)) return false;
        }
        return true;
    }
    r[A14] = rd_word(c,setup.rumble);
    if (!r[A14]) return true;
    { const Frame frame(c); royal_lineup(c); }
    if (coop_cpu_teammate) return create_coop_trios(c);
    r[A0] = setup.final_lineup;
    r[A1] = (rd_long(c,r[A0]) & 0xffffu) | 0x02000000u;
    wr_long(c,rd_long(c,setup.current),r[A1]);
    wr_word(c,setup.opponents,2);
    wr_long(c,setup.final_ptr,r[A0]+16);
    return opponents(c,false);
}

bool create_ring(gsp_t *c)
{
    if (!create(c,G::CROWD_PID,setup.crowd) || !create(c,G::TIMER_PID,setup.timer) ||
        !create(c,G::ZSHIFT_PID,setup.shift) || !create(c,G::FLASH_PID,setup.flashes)) return false;
    wr_long(c,setup.counter_slot,0);
    c->r[A14] = rd_word(c,setup.rumble);
    if (c->r[A14] || eight_on_one(c)) {
        if (!create(c,G::WCOUNT_PID,setup.counter)) return false;
        wr_long(c,setup.counter_slot,c->r[A0]);
    }
    constexpr unsigned banks[] = {G::ROPE_FRONT,G::ROPE_BACK,G::ROPE_LEFT,G::ROPE_RIGHT};
    for (unsigned i = 0; i < 4; ++i) {
        c->r[A11] = banks[i];
        if (!create(c,G::ROPE_PID,setup.rope)) return false;
        wr_long(c,setup.rope_slots[i],c->r[A0]);
    }
    return true;
}

int prepare_ring(gsp_t *c)
{
    auto &r = c->r;
    clean_game_palettes(c);
    r[A0] = 1;
    wr_word(c,setup.page_flip,1);
    wr_word(c,setup.halt,1);
    if (!call_cpp<position_match_camera>(c)) return 1;
    if (final_ladder_match(c)) wr_long(c,setup.final_ptr,setup.final_lineup+24);
    wr_long(c,setup.flip_height,G::ZFLIP_POS);
    r[A0] = setup.ring;
    wr_long(c,setup.backgrounds,r[A0]);
    if (!call_cpp<update_main_background>(c)) return 1;
    r[A0] = 0;
    for (auto address : {setup.message,setup.messages,setup.combo_flash}) wr_long(c,address,0);
    wr_word(c,setup.flash,0);
    if (!call_cpp<stop_endless_sound>(c) || !create_ring(c)) return 1;
    for (auto address : setup.reset_words) wr_word(c,address,0);
    for (unsigned i = 0; i < 3; ++i) wr_long(c,setup.wins_obj+i*32,0);
    r[A14] = rd_word(c,setup.status);
    r[A0] = r[A14] == 3 || !r[A14] ? eq::audit::AUD_VSHUMS : eq::audit::AUD_VSCPUS;
    if (r[A14]) increment_game_counter(c, r[A0], setup.bad_audit);
    if (!call_cpp<clear_match_processes>(c) || !call_cpp<initialize_match_health>(c) || !create_teams(c) ||
        !create(c,G::REWIRE_PID,setup.rewire)) return 1;

    uint32_t music = 16;
    r[A14] = rd_word(c,setup.rumble);
    if (!r[A14] && !eight_on_one(c)) {
        const auto hcount = rd_word(c,eq::gsp::HCOUNT);
        r[A14] = gsp_srl(c,hcount,1);
        music = (hcount & 1) ? 15 : 25;
    }
    wr_word(c, setup.music, music);
    if (!call_sound_word(c, music)) return 1;
    for (auto sound : {0x55ab+5,0xff00,2065})
        if (!call_sound_word(c, static_cast<uint32_t>(sound))) return 1;
    clear_speech_history(c);
    { Frame frame(c); init_joystat(c); }
    { Frame frame(c); init_joy_dtime(c); }
    if (!call_cpp<count_extra_wrestlers>(c) || !call_cpp<init_special_collision_lists>(c)) return 1;
    wr_word(c,setup.over,0);
    if (!call_cpp<reset_ladder_renderer>(c) || !call_cpp<init_skirts>(c)) return 1;
    return sleep(c,setup.sleep,1,setup.wake_background);
}

int start_match(gsp_t *c)
{
    c->r[A14] = rd_word(c,setup.status);
    if (!c->r[A14]) return prepare_ring(c);
    c->r[A14] = gsp_add(c,rd_word(c,setup.total),1,0);
    wr_word(c,setup.total,c->r[A14]);
    return begin_match_wipe(c);
}

int refresh_background(gsp_t *c)
{
    if (!call_cpp<update_main_background>(c)) return 1;
    return sleep(c,setup.sleep,1,setup.wake_voice);
}

int introduce_match(gsp_t *c)
{
    bool announced = false;
    c->r[A14] = gsp_sub(c,rd_word(c,setup.total),1,0);
    if (!c->r[A14]) {
        if (!create(c,G::SKIRT_PID,setup.skirts)) return 1;
        c->r[A0] = rd_word(c,setup.status);
        if (!gsp_sub(c,c->r[A0],3,0)) {
            if (!call_cpp<add_voice>(c,{{A0,0xe0}}) || !call_cpp<add_voice>(c,{{A0,0x1fa}})) return 1;
            announced = true;
        }
    }
    if (!announced) {
        draw_zero_to(c, 5);
        const bool none = c->r[A0] == 0 && c->r[A1] == 0;
        if (none && !call_cpp<add_voice>(c,{{A0,eq::sound::THIS_IS_FOR_THE_MARBLES}})) return 1;
    }
    if (!call_cpp<update_main_background>(c)) return 1;
    return sleep(c,setup.sleep,2,setup.wake_meters);
}

int open_ring(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<update_main_background>(c)) return 1;
    r[A8] = 0;
    r[A9] = 1;
    r[A0] = rd_word(c,setup.status);
    if (!r[A0]) {
        r[A8] = 2;
        r[A9] = 3;
    } else {
        r[A14] = rd_word(c,setup.rumble);
        if (r[A14]) r[A9] = 2;
        else if (r[A0] != 3) {
            r[A0] = gsp_srl(c,r[A0],1);
            if (r[A0]) r[A8] = 2;
            else r[A9] = 2;
        }
    }
    if (!create(c,G::METER_PID,setup.meters)) return 1;
    wr_word(c,setup.display,1);
    wr_word(c,setup.sky,0);
    if (!create(c,G::SET_IMAGES_PID,setup.images)) return 1;
    r[A8] = 18;
    r[A9] = 4;
    return move_ladder_doors(c, {PanelExit::match_opened, r[A0]});
}
} // namespace

int start_match_bout(gsp_t *c) { return start_match(c); }

int finish_match_wipe(gsp_t *c)
{
    c->r[A14] = 0;
    for (auto address : {setup.pins[0],setup.pins[1],setup.finish}) wr_word(c,address,0);
    for (auto award : setup.awards) if (!call_cpp<reset_round_awards>(c,{{A14,award}})) return 1;
    return prepare_ring(c);
}

int finish_match_opening(gsp_t *c, uint32_t image_task)
{
    set_result_flags(c, c->r[A0] = image_task);
    if (!call_cpp<remove_process>(c)) return 1;
    c->r[A0] = setup.idle_renderer;
    wr_long(c,setup.renderer,c->r[A0]);
    for (unsigned side = 0; side < 2; ++side) {
        c->r[A1] = side;
        { Frame frame(c); get_process_ptr(c); }
        c->r[A14] = (side ? 14 : 10)*60;
        wr_word(c,c->r[A0]+P::DELAY_METER,c->r[A14]);
    }
    wr_word(c,setup.bg_count,1);
    c->r[A14] = 0;
    wr_word(c,setup.announced,0);
    return first_match_tick(c);
}

bool resume_match_after_open(gsp_t *c)
{
    if (!setup.start || program_counter(c) != setup.open_return || !find_native(setup.start)) return false;
    const auto image_task = load_field(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    finish_match_opening(c, image_task);
    return true;
}

bool register_match_setup(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_award_totals(s);
    bind_match_wipe(s);
    bind_starting_health(s);
    bind_ladder_table(s);
    bind_voice_queue(s);
    setup = {s("start_match"),s("PRCSLP"),s("WRESTLE::__blk363.marked_snd.wake1"),s("WRESTLE::__blk363.marked_snd.wake2"),
             s("WRESTLE::INTRO_DONE.wake"),s("WRESTLE::meter_pointers_set.after_open_progress_screen"),
             s("PSTATUS"),s("total_matches"),{s("p1pins"),s("p2pins")},s("finish_completed"),
             {s("p1mtch_award"),s("p1rnd_award")},s("dpageflip"),s("HALT"),s("FINAL_BATTLE_LINEUP"),
             s("FINAL_PTR"),s("ZFLIP_POS_VAR"),s("ring_mod"),s("BAKMODS"),s("message_flag"),s("MESSAGE_FLAGS"),
             s("FLASH_FLAG"),s("COMBO_FLASH_FLAG"),s("crowd_anim"),s("match_timer"),s("SHIFT_BARS_IN_Z"),
             s("maybe_do_flashes"),s("wrestler_count_proc"),s("royal_rumble"),s("wrestler_counter"),s("rope"),
             {s("front_rproc"),s("back_rproc"),s("left_rproc"),s("right_rproc")},
             {s("match_winner"),s("DAM_MULT"),s("combo_audit_done"),s("no_debris"),s("any_hits"),s("PERFECT_WINS"),s("MUSIC_HAP")},
             s("WINS_OBJ"),s("BAD_AUD"),s("wrestler_main"),s("getup_meter"),s("CURRENT_LADDER"),
             s("NUM_OPPS"),{s("index1"),s("index2")},s("buddy_mode_checked"),s("buddy_mode_on"),
             {s("p1powerup_request"),s("p2powerup_request")},s("rewire_monitor"),
             s("temp_music"),s("match_over"),s("CHANGE_SKIRTS"),s("meters"),
             s("DISPLAYON"),s("IRQSKYE"),s("DO_SET_IMAGES"),s("DUMRETS"),s("WHICH_SCREEN"),s("bgnd_cntr"),s("annc_rnd_winner_done")};
    if (!error.empty()) return false;
    const std::pair<uint32_t,gsp_native_fn> entries[] = {{setup.start,start_match},{setup.wake_background,refresh_background},
        {setup.wake_voice,introduce_match},{setup.wake_meters,open_ring}};
    for (const auto &[pc,fn] : entries)
        if (!register_native_entry(pc,fn,"WRESTLE: match setup")) { error="cannot register match setup"; return false; }
    return true;
}
}

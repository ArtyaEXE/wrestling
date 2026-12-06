// PROGRESS.ASM PUT_UP_PROGRESS (JSRP'd from SELECT): the ladder page built - the screen wiped (SPECIAL_WIPEOUT),
// the background, tonight's matchup and belt titles, the beaten opponents lying behind and those to come, the
// ladder bits - then opened (JSRP OPEN_SCREEN_LINE) and the runner started; MOVE_PROGRESS (ladder_scroll.cpp) on.
#include "game/award_icons.h"
#include "game/background.h"
#include "game/high_scores.h"
#include "game/ladder_match.h"
#include "game/lifebar.h"
#include "game/match_flow.h"
#include "game/match_setup.h"
#include "game/progress_ladder.h"
#include "game/round_reset.h"
#include "game/sound_port.h"
#include "game/text_render.h"
#include "game/screen_wipe.h"
#include "game/mproc.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;

struct {
    uint32_t after_wipe, vince, halt, dtype, sky, world_x, world_y, flash_flag, pageflip, scrnlr,
        bakmods, bmod, objid, matchup, tonite, type_setup, wwf_belt,
        inter_belt, belt_setup, belt_str, belt, match_time, current, ladder, num_opps, old_opps,
        temp_wrestler, gamstate, index[2], pstatus, music_hap, music, temp,
        image_flash_process, after_open, temp_speed, processes,
        running;
} a;

native::Probe start("PUT_UP_PROGRESS"), dead("PUT_UP_PROGRESS: beaten opponents"), music("PUT_UP_PROGRESS: music"),
    eight("PUT_UP_PROGRESS: 8 on 1 - the others lying"), opened("PUT_UP_PROGRESS: opened, running");

uint32_t ld(gsp_t *c, uint32_t at) { return load_field(c, at, 1); }

// A titled line of text: the message header, TYPTEXT|SUBOVRHED objects, the string printed.
bool title(gsp_t *c, uint32_t header, uint32_t string, bool centered)
{
    auto &r = c->r;
    if (!call_cpp<setup_message>(c, {{A2, header}})) return false;
    r[A0] = G::CLSNEUT | G::TYPTEXT | G::SUBOVRHED;
    wr_word(c, a.objid, r[A0]);
    r[A4] = string;
    Frame print(c);
    return centered ? print_centered_text(c) : print_left_text(c, string);
}

// The ladder's wrestlers (CREATE_TEMP_WRESTLER super processes) for the lineup a4 (a byte each), numbers from a10.
bool create_wrestlers(gsp_t *c)
{
    auto &r = c->r;
    do {
        choose_lineup_wrestler(c);
        r[A8] = eq::plyr::PTYPE_DRONE;
        r[A9] = eq::plyr::PSIDE_PLYR1;
        if (!call_cpp<create_special_process>(c, {{A1, G::WMAINT_PID}, {A7, a.temp_wrestler}})) return false;
        r[A4] = gsp_srl(c, r[A4], 8);
        r[A10] = gsp_add(c, r[A10], 1, 0);
        r[A3] = gsp_sub(c, r[A3], 1, 0);
    } while (r[A3] != 0);
    return true;
}

// The screen wiped: the page.
int build_page(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<clear_match_processes>(c) || !call_sound_word(c, 2056) || !create(c, 0, a.vince)) return 1;
    r[A0] = 0;
    for (auto at : {a.halt, a.dtype, a.sky}) wr_word(c, at, 0);
    wr_long(c, a.world_x, 0);
    wr_long(c, a.world_y, 0);
    wr_word(c, a.flash_flag, 0);
    wr_word(c, a.pageflip, 1);
    store_field(c, a.scrnlr, 1, eq::display::SCRNEND);
    store_field(c, a.bakmods, 1, a.bmod);
    if (!call_cpp<update_main_background>(c) || !call_cpp<draw_progress_icons>(c)) return 1;
    if (!title(c, a.matchup, a.tonite, false) || !call_cpp<start_credit_panel>(c) ||
        !title(c, a.matchup, a.tonite, false))
        return 1;
    if (!title(c, a.type_setup, rd_word(c, a.belt) ? a.wwf_belt : a.inter_belt, true) || !call_cpp<start_credit_panel>(c) ||
        !title(c, a.belt_setup, a.belt_str, true))
        return 1;
    wr_word(c, a.match_time, 10);
    r[A10] = ld(c, a.current);
    gsp_sub(c, r[A10], a.ladder, 0);
    if (static_cast<int32_t>(r[A10]) >= static_cast<int32_t>(a.ladder)) {
        native::hit(dead);
        r[A1] = ld(c, r[A10]);
        count_ladder_opponents(c);
        wr_word(c, a.old_opps, r[A3]);
        r[A4] = ld(c, r[A10]);
        r[A10] = 4;
        if (!create_wrestlers(c)) return 1;
        r[A10] = ld(c, a.current);
    }
    { Frame frame(c); advance_ladder(c); }
    r[A14] = G::INPREGAME2;
    wr_word(c, a.gamstate, r[A14]);
    count_ladder_opponents(c);
    r[A8] = eq::plyr::PTYPE_DRONE;
    r[A9] = eq::plyr::PSIDE_PLYR1;
    r[A10] = 0;
    r[A11] = rd_word(c, a.index[0]);
    const auto pstatus = rd_word(c, a.pstatus);
    r[A0] = gsp_srl(c, pstatus, 1);
    if (!(pstatus & 1)) r[A11] = rd_word(c, a.index[1]);
    save_register(c, r[A11]);
    if (!call_cpp<create_special_process>(c, {{A1, G::WMAINT_PID}, {A7, a.temp_wrestler}})) return 1;
    r[A11] = restore_register(c);
    r[A0] = rd_word(c, a.music_hap);
    if (!r[A0]) {
        native::hit(music);
        r[A11] = (r[A11] << 4) + a.music;
        if (!call_sound_word(c, rd_word(c, r[A11]))) return 1;
    }
    r[A3] = rd_word(c, a.num_opps);
    r[A10] = ld(c, a.current);
    r[A4] = ld(c, r[A10]);
    r[A10] = 1;
    if (!create_wrestlers(c)) return 1;
    if (eight_on_one(c)) {
        native::hit(eight);
        initialize_temporary_ladder(c);
        r[A10] = ld(c, a.current);
        r[A4] = ld(c, r[A10]);
        r[A1] = 3;
        r[A2] = 9;
        do {
            r[A0] = r[A4] & 0xFF;
            r[A14] = ((7 - r[A0]) << 3) + a.temp;
            write_raw(c, r[A14], 8, r[A2]);
            r[A4] >>= 8;
        } while (--r[A1]);
        r[A10] = a.temp;
        r[A11] = 0;
        while (r[A10] != a.temp + 8 * 8) {
            r[A2] = gsp_sext(read_raw(c, r[A10], 8), 8);
            r[A10] += 8;
            if (r[A2] == 9) continue;
            if (!call_cpp<create_other_bodies>(c)) return 1;
            r[A11] = gsp_add(c, r[A11], 1, 0);
        }
    }
    if (!call_cpp<update_ladder_images>(c) || !call_cpp<draw_ladder_bits>(c) || !create(c, 0, a.image_flash_process)) return 1;
    r[A8] = 10;
    r[A9] = gsp_sub(c, 0, 2, 0);
    return move_screen_lines(c, {PanelExit::progress_opened, r[A0]});
}

// PUT_UP_PROGRESS: CALLA SPECIAL_WIPEOUT (it waits for the display), back at build_page.
int put_up_progress(gsp_t *c)
{
    native::hit(start);
    return begin_special_wipe(c, WipeCaller::ladder);
}

int opened_page(gsp_t *c)
{
    const auto image_task = load_field(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    return finish_progress_opening(c, image_task);
}
} // namespace

int finish_progress_opening(gsp_t *c, uint32_t image_task)
{
    auto &r = c->r;
    native::hit(opened);
    r[A0] = image_task;
    if (!call_cpp<remove_process>(c)) return 1;
    r[A0] = 4u << 16;
    store_field(c, a.temp_speed, 1, r[A0]);
    save_register(c, r[A13]);
    r[A13] = load_wrestler_at_slot(c, a.processes);
    if (!call_cpp<start_ladder_animation>(c, {{A2, a.running}})) return 1;
    r[A13] = restore_register(c);
    r[A9] = 4u << 16;
    r[A8] = 100;
    return start_ladder_scroll(c);
}

bool resume_ladder_opening(gsp_t *c, uint32_t parent)
{
    if (!a.after_open || parent != a.after_open) return false;
    const auto *entry = find_native_entry(parent);
    if (!entry || entry->fn != opened_page) return false;
    opened_page(c);
    return true;
}

int start_progress_page(gsp_t *c) { return put_up_progress(c); }

bool register_progress_page(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_lists(s);
    bind_round_reset(s);
    bind_background_scene(s);
    bind_bonus_icons(s);
    bind_score_rows(s);
    bind_credit_panel(s);
    bind_sound_port(s);
    bind_ladder_display(s);
    bind_ladder_opponent_art(s);
    bind_ladder_match(s);
    bind_screen_wipe(s, WipeCaller::ladder, "PUT_UP_PROGRESS", "PROGRESS::PUT_UP_PROGRESS.after_special_wipeout", build_page);
    a.after_wipe = s("PROGRESS::PUT_UP_PROGRESS.after_special_wipeout");
    a.vince = s("VINCE_START_GAME");
    a.halt = s("HALT");
    a.dtype = s("dtype");
    a.sky = s("IRQSKYE");
    a.world_x = s("WORLDTLX");
    a.world_y = s("WORLDTLY");
    a.flash_flag = s("FLASH_FLAG");
    a.pageflip = s("dpageflip");
    a.scrnlr = s("SCRNLR");
    a.bakmods = s("BAKMODS");
    a.bmod = s("__blk462#PROGRESS_BMOD");
    a.objid = s("mess_objid");
    a.matchup = s("tonites_matchup");
    a.tonite = s("tonites_str");
    a.type_setup = s("type_setup");
    a.wwf_belt = s("wwf_belt_str");
    a.inter_belt = s("inter_belt_str");
    a.belt_setup = s("belt_setup");
    a.belt_str = s("belt_str");
    a.belt = s("belt_type");
    a.match_time = s("match_time");
    a.current = s("CURRENT_LADDER");
    a.ladder = s("LADDER");
    a.num_opps = s("NUM_OPPS");
    a.old_opps = s("NUM_OLD_OPPS");
    a.temp_wrestler = s("CREATE_TEMP_WRESTLER");
    a.gamstate = s("GAMSTATE");
    a.index[0] = s("index1");
    a.index[1] = s("index2");
    a.pstatus = s("PSTATUS");
    a.music_hap = s("MUSIC_HAP");
    a.music = s("WHICH_MUSIC");
    a.temp = s("TEMP_LADDER");
    a.image_flash_process = s("DO_SET_IMAGE_AND_FLASH");
    a.after_open = s("PROGRESS::NO_IT_IS_NOT_8_ON_1.after_open_screen_line");
    a.temp_speed = s("TEMP_SPEED");
    a.processes = s("process_ptrs");
    a.running = s("running_addr");
    if (!error.empty()) return false;
    if (!register_native(s("PUT_UP_PROGRESS"), 1, put_up_progress, "PUT_UP_PROGRESS") ||
        !register_native_entry(a.after_wipe, build_page, "PUT_UP_PROGRESS: wiped") ||
        !register_native_entry(a.after_open, opened_page, "PUT_UP_PROGRESS: opened")) {
        error = "cannot register PUT_UP_PROGRESS";
        return false;
    }
    return true;
}
} // namespace wwf::game

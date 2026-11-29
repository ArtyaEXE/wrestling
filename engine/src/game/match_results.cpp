// WRESTLE.ASM: win streaks, the Royal Rumble damage result and a new challenger.
#include "game/match_flow.h"
#include "game/cmos.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "game/sound_port.h"
#include "xlat/eq.h"

namespace wwf::game
{
namespace
{
namespace G = eq::game;
namespace P = eq::plyr;
namespace M = eq::mproc;
struct {
    uint32_t players, status, winner, streak[2], previous[2], cpu_streak, awards[2], arm, reset, inc;
    uint32_t damage, message_id, message_setup, print, decimal, copy_rom, copy, append, append_rom;
    uint32_t line[2], player_text, inflicted, percent, buffer, cycle, sleep, min_wake, button_wake;
    uint32_t ladder, halt, active, challenger_lines[2], challenger_text[2], images, fade_list, fade, interrupt_wake;
    uint32_t stop_audio, reset_voice, volume, no_pin;
} result;
native::Probe damage_tie("damage summary: tied damage"), interrupted_loss("challenger: human already lost");

bool increment_streaks(gsp_t *c)
{
    auto &r = c->r;
    for (unsigned side = 0; side < 2; ++side)
        wr_word(c, result.previous[side], rd_word(c, result.streak[side]));
    r[A14] = rd_word(c, result.status);
    r[A0] = rd_word(c, result.winner) & r[A14];
    for (unsigned side = 0; side < 2; ++side) {
        r[A1] = gsp_add(c, rd_word(c, result.streak[side]), 1, 0);
        if (!(r[A0] & (1u << side))) r[A1] = 0;
        r[A12] -= c->fs[1];
        gsp_st(c, r[A12], 1, r[A2]);
        if (!call(c, result.arm, {{A2, side}})) return false;
        r[A2] = gsp_ld(c, r[A12], 1);
        r[A12] += c->fs[1];
        wr_word(c, result.streak[side], r[A1]);
        set_result_flags(c, r[A1]);
        if (!r[A1] && !call(c, result.reset, {{A14, result.awards[side]}})) return false;
    }
    r[A14] = rd_word(c, result.status);
    if (!gsp_sub(c, r[A14], 3, 0)) return true;
    r[A0] = rd_word(c, result.winner);
    if (gsp_sub(c, r[A14], r[A0], 0)) {
        const int streak = static_cast<int32_t>(rd_word(c, result.cpu_streak));
        r[A14] = gsp_sub(c, streak < 0 ? static_cast<uint32_t>(streak) : 0u, 1, 0);
        wr_word(c, result.cpu_streak, r[A14]);
        wr_word(c, result.cpu_streak + 16, r[A14]);
    } else {
        r[A0] = result.cpu_streak + (r[A0] - 1) * 16;
        const int streak = static_cast<int32_t>(rd_word(c, r[A0]));
        r[A14] = gsp_add(c, streak < 0 ? 0u : static_cast<uint32_t>(streak), 1, 0);
        wr_word(c, r[A0], r[A14]);
    }
    return true;
}

int damage_summary(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A0, A1, A2, A4, A8, A9, A10, A11}) {
        r[A12] -= 32;
        wr_long(c, r[A12], r[reg]);
    }
    wr_long(c, result.damage, 0);
    uint32_t total = 0;
    for (auto slot = result.players; const auto wrestler = rd_long(c, slot); slot += 32) {
        if (rd_word(c, wrestler + P::PLYR_TYPE) != P::PTYPE_PLAYER) continue;
        const auto damage = rd_word(c, wrestler + P::DAMAGE_GIVEN);
        total += damage;
        wr_word(c, result.damage + rd_word(c, wrestler + P::PLYRNUM) * 16, damage);
    }
    const auto left = rd_word(c, result.damage), right = rd_word(c, result.damage + 16);
    if (left == right) native::hit(damage_tie);
    const bool first = static_cast<int32_t>(left) > static_cast<int32_t>(right);
    r[A11] = first ? 1 : 2;
    r[A8] = first ? left : right;
    r[A1] = total;
    r[A9] = r[A8];
    r[A10] = 100;
    gsp_mpyu(c, A10, A9);
    gsp_divu(c, A1, A9); // The board leaves the dividend in place on a zero total.
    for (unsigned i = 0; i < 2; ++i) {
        if (!call(c, result.message_setup, {{A2, result.line[i]}})) return 1;
        r[A4] = G::CLSDEAD;
        wr_word(c, result.message_id, r[A4]);
        if (!call(c, result.decimal, {{A0, i ? r[A9] : r[A11]}, {A1, i ? 100u : 2u}})) return 1;
        if (i) {
            if (!call(c, result.copy)) return 1;
        } else if (!call(c, result.copy_rom, {{A4, result.player_text}}) || !call(c, result.append))
            return 1;
        if (!call(c, result.append_rom, {{A4, i ? result.percent : result.inflicted}}) ||
            !call(c, result.print, {{A4, result.buffer}}))
            return 1;
    }
    if (!call(c, result.cycle)) return 1;
    r[A8] = r[A0];
    set_result_flags(c, eq::display::TSEC);
    return sleep(c, result.sleep, eq::display::TSEC, result.min_wake);
}

int start_damage_wait(gsp_t *c)
{
    c->r[A9] = 2 * eq::display::TSEC;
    set_result_flags(c, c->r[A9]);
    return sleep(c, result.sleep, 1, result.button_wake);
}

int wait_damage(gsp_t *c)
{
    {
        Frame f(c);
        poll_held_controls(c, HeldControls::active_buttons);
    }
    if (c->z && --c->r[A9]) return sleep(c, result.sleep, 1, result.button_wake);
    if (!call_cpp<remove_process>(c, {{A0, c->r[A8]}})) return 1;
    for (int reg : {A11, A10, A9, A8, A4, A2, A1, A0}) {
        c->r[reg] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
    return return_to_match_flow(c, result.inc);
}

int challenger(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, result.halt, 1);
    const auto winner = rd_word(c, result.winner);
    const auto human_bit = rd_long(c, result.players) ? 1u : 2u;
    if (!(winner & human_bit)) {
        if (winner) {
            native::hit(interrupted_loss);
            wr_word(c, result.status, human_bit ^ 3);
        }
        wr_long(c, result.ladder, rd_long(c, result.ladder) - 32);
    }
    for (auto id : {G::ANNC_PID, G::CYCPID})
        if (!call_cpp<remove_masked_processes>(c, {{A0, id}, {A1, ~0u}})) return 1;
    const auto text = G::CLSNEUT | G::TYPTEXT;
    for (auto id : {G::SUBTXT, G::SUBMES1}) {
        Frame f(c);
        delete_objects_by_id(c, text | id);
    }
    for (unsigned i = 0; i < 2; ++i) {
        if (!call(c, result.message_setup, {{A2, result.challenger_lines[i]}})) return 1;
        r[A0] = text | G::SUBMES1;
        wr_word(c, result.message_id, r[A0]);
        if (!call(c, result.print, {{A4, result.challenger_text[i]}})) return 1;
    }
    {
        Frame f(c);
        clean_palettes(c);
    }
    r[A3] = result.active;
    while ((r[A3] = rd_long(c, r[A3])) != 0) {
        r[A0] = rd_long(c, r[A3] + M::PWAKE);
        r[A14] = gsp_add(c, rd_word(c, r[A3] + M::PTIME), 3 * 60, 0);
        wr_word(c, r[A3] + M::PTIME, r[A14]);
    }
    if (!create(c, G::SET_IMAGES_PID, result.images)) return 1;
    r[A10] = result.fade_list;
    if (!create(c, G::FADE_PID, result.fade)) return 1;
    set_result_flags(c, 120);
    return sleep(c, result.sleep, 120, result.interrupt_wake);
}

int restart_after_challenger(gsp_t *c)
{
    if (!call(c, result.stop_audio) || !call(c, result.reset_voice) ||
        !call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJVOLUME}}))
        return 1;
    if (c->r[A0] > 255) c->r[A0] = 28;
    if (!call(c, result.volume)) return 1;
    c->r[A0] = 1;
    wr_word(c, result.no_pin, 1);
    if (!call_cpp<send_sound_word>(c, {{A3, 11}})) return 1;
    return start_game_flow(c);
}
} // namespace

int show_match_damage(gsp_t *c) { return damage_summary(c); }

bool register_match_results(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    result = {s("process_ptrs"),
              s("PSTATUS"),
              s("match_winner"),
              {s("p1winstreak"), s("p2winstreak")},
              {s("p1oldwinstreak"), s("p2oldwinstreak")},
              s("p1winstreakd"),
              {s("p1ws_award"), s("p2ws_award")},
              s("arm_winstreak_award"),
              s("rst_winstreak_awards"),
              s("increment_wincount"),
              s("plyr_dmg_given"),
              s("mess_objid"),
              s("setup_message"),
              s("print_string_C2"),
              s("dec_to_asc"),
              s("copy_rom_string"),
              s("copy_string"),
              s("concat_string"),
              s("concat_rom_string"),
              {s("pprompt_setup"), s("pct_damage_setup")},
              s("pprompt"),
              s("ydid_prompt"),
              s("pct_damage"),
              s("message_buffer"),
              s("hscore_colcyc"),
              s("PRCSLP"),
              s("WRESTLE::__blk347.p1_most.wake"),
              s("WRESTLE::__blk347.wait_lp.wake"),
              s("CURRENT_LADDER"),
              s("HALT"),
              s("ACTIVE"),
              {s("WRESTLE::LN1b_setup"), s("WRESTLE::LN2b_setup")},
              {s("__blk314#str_game"), s("__blk314#str_over")},
              s("DO_SET_IMAGES"),
              s("__blk314#no_fade"),
              s("fade_down_half"),
              s("WRESTLE::__blk314.x.wake"),
              s("KILL_ALL_CHANNELS"),
              s("RESET_VOICE_QUEUE"),
              s("set_volume"),
              s("no_pin_check")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {result.inc, [](gsp_t *c) { return increment_streaks(c) ? returns(c) : 1; }},
        {s("show_most_damage"), damage_summary},
        {result.min_wake, start_damage_wait},
        {result.button_wake, wait_damage},
        {s("game_interrupt"), challenger},
        {result.interrupt_wake, restart_after_challenger}};
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!gsp_native_register(address, 1, fn, "WRESTLE: match results")) {
            error = "cannot register match results";
            return false;
        }
    return true;
}
} // namespace wwf::game

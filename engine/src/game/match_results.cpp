// WRESTLE.ASM: win streaks, the Royal Rumble damage result and a new challenger.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/match_flow.h"
#include "game/text_render.h"
#include "game/high_scores.h"
#include "game/sound_effects.h"
#include "game/announcer_queue.h"
#include "game/cmos.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "game/sound_port.h"
#include "game/award_icons.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game
{
namespace
{
namespace G = eq::game;
namespace P = eq::plyr;
namespace M = eq::mproc;
struct {
    uint32_t players, status, winner, streak[2], previous[2], cpu_streak, awards[2], inc;
    uint32_t damage, message_id;
    uint32_t line[2], player_text, inflicted, percent, buffer, sleep, min_wake, button_wake;
    uint32_t ladder, halt, active, challenger_lines[2], challenger_text[2], images, fade_list, fade, interrupt_wake;
    uint32_t no_pin;
} result;
struct {
    uint32_t start, tick, elapsed, rumble, winner, players, starts, played, round;
    uint32_t opponents, ladder, wrestler_table, selected[2], bad;
} stats;
native::Probe damage_tie("damage summary: tied damage"), interrupted_loss("challenger: human already lost");

} // namespace

bool increment_streaks(gsp_t *c)
{
    auto &r = c->r;
    for (unsigned side = 0; side < 2; ++side)
        wr_word(c, result.previous[side], rd_word(c, result.streak[side]));
    r[A14] = rd_word(c, result.status);
    r[A0] = rd_word(c, result.winner) & r[A14];
    for (unsigned side = 0; side < 2; ++side) {
        const auto next = gsp_add(c, rd_word(c, result.streak[side]), 1, 0);
        const auto streak = r[A1] = (r[A0] & (1u << side)) ? next : 0;
        const auto a2 = saved_register_value(c, r[A2]);
        const auto process_stack = r[A12] - c->fs[1];
        store_field(c, process_stack, 1, r[A2]);
        r[A2] = side;
        arm_streak_award(c, streak, side, process_stack);
        r[A2] = a2;
        wr_word(c, result.streak[side], r[A1]);
        set_result_flags(c, r[A1]);
        if (!r[A1]) clear_streak_awards(c, result.awards[side]);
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

namespace {
struct DamageWait {
    uint32_t colour_cycle;
    uint32_t ticks_left;
};

DamageWait resume_damage_wait(gsp_t *c)
{
    if (c->running_slice != GSP_DIRECT_TASK) return {c->r[A8], c->r[A9]};
    const Process task(c);
    return {rd_long(c, task.base + M::PA8), rd_long(c, task.base + M::PA9)};
}

int damage_summary(gsp_t *c)
{
    auto &r = c->r;
    save_process_registers(c, {A0, A1, A2, A4, A8, A9, A10, A11});
    wr_long(c, result.damage, 0);
    uint32_t total = 0;
    for (auto slot = result.players; const auto wrestler = wrestler_at_slot(c, slot); slot += 32) {
        if (fighter_word(c, wrestler, FighterWord::control_type) != P::PTYPE_PLAYER) continue;
        const auto damage = rd_word(c, wrestler + P::DAMAGE_GIVEN);
        total += damage;
        wr_word(c, result.damage + fighter_word(c, wrestler, FighterWord::roster_slot) * 16, damage);
    }
    const auto left = rd_word(c, result.damage), right = rd_word(c, result.damage + 16);
    if (left == right) native::hit(damage_tie);
    const bool first = static_cast<int32_t>(left) > static_cast<int32_t>(right);
    const auto leader = r[A11] = first ? 1u : 2u;
    const auto damage = r[A8] = first ? left : right;
    const auto scaled = unsigned_product(damage, 100, c->fs[1]);
    const auto share = unsigned_quotient(static_cast<uint32_t>(scaled), total);
    r[A1] = total;
    r[A9] = share.value;
    r[A10] = 100;
    c->v = share.overflow;
    c->z = share.overflow ? scaled == 0 : share.value == 0;
    for (unsigned i = 0; i < 2; ++i) {
        if (!call_cpp<setup_message>(c, {{A2, result.line[i]}})) return 1;
        r[A4] = G::CLSDEAD;
        wr_word(c, result.message_id, r[A4]);
        if (!call_cpp<format_decimal_text>(c, {{A0, i ? share.value : leader}, {A1, i ? 100u : 2u}})) return 1;
        if (i) {
            if (!call_cpp<copy_formatted_text>(c)) return 1;
        } else if (!call_cpp<copy_rom_text>(c, {{A4, result.player_text}}) || !call_cpp<append_formatted_text>(c))
            return 1;
        if (!call_cpp<append_rom_text>(c, {{A4, i ? result.percent : result.inflicted}}) ||
            !call_cpp<print_centered_text>(c, {{A4, result.buffer}}))
            return 1;
    }
    if (!call_cpp<colour_cycle_blue>(c)) return 1;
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
    auto wait = resume_damage_wait(c);
    uint32_t held;
    {
        Frame f(c);
        held = poll_held_controls(c, HeldControls::active_buttons);
    }
    if (held == 0 && --wait.ticks_left) {
        // The saved process slot uses A8/A9 for the colour cycle and remaining time.
        c->r[A8] = wait.colour_cycle;
        c->r[A9] = wait.ticks_left;
        return sleep(c, result.sleep, 1, result.button_wake);
    }
    if (!call_cpp<remove_process>(c, {{A0, wait.colour_cycle}})) return 1;
    restore_process_registers(c, {A11, A10, A9, A8, A4, A2, A1, A0});
    return finish_damage_summary(c, result.inc);
}

int challenger(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, result.halt, 1);
    const auto winner = rd_word(c, result.winner);
    const auto human_bit = wrestler_at_slot(c, result.players) ? 1u : 2u;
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
        if (!call_cpp<setup_message>(c, {{A2, result.challenger_lines[i]}})) return 1;
        r[A0] = text | G::SUBMES1;
        wr_word(c, result.message_id, r[A0]);
        if (!call_cpp<print_centered_text>(c, {{A4, result.challenger_text[i]}})) return 1;
    }
    clean_game_palettes(c);
    r[A3] = result.active;
    while ((r[A3] = rd_long(c, r[A3])) != 0) {
        r[A0] = process_wake_address(c, r[A3]);
        r[A14] = gsp_add(c, process_ticks(c, r[A3]), 3 * 60, 0);
        set_process_ticks(c, r[A3], r[A14]);
    }
    if (!create(c, G::SET_IMAGES_PID, result.images)) return 1;
    r[A10] = result.fade_list;
    if (!create(c, G::FADE_PID, result.fade)) return 1;
    set_result_flags(c, 120);
    return sleep(c, result.sleep, 120, result.interrupt_wake);
}

int restart_after_challenger(gsp_t *c)
{
    if (!call_cpp<stop_sound_channels>(c)) return 1;
    { const Frame frame(c); reset_voice_queue(c); }
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJVOLUME}})) return 1;
    if (c->r[A0] > 255) c->r[A0] = 28;
    if (!call_cpp<set_master_volume>(c)) return 1;
    c->r[A0] = 1;
    wr_word(c, result.no_pin, 1);
    if (!call_sound_word(c, 11)) return 1;
    return start_game_flow(c);
}
} // namespace

int show_match_damage(gsp_t *c) { return damage_summary(c); }

// The game uses elapsed match time and wrestler records on the result and high-score screens.
void record_match_result(gsp_t *c)
{
    namespace A = eq::audit;
    auto &r = c->r;
    r[A1] = (rd_long(c, stats.tick) - rd_long(c, stats.start)) / 55;
    wr_word(c, stats.elapsed, r[A1]);
    r[A14] = rd_word(c, stats.rumble);
    if (r[A14]) return;
    const auto players = rd_word(c, stats.players), winner = rd_word(c, stats.winner);
    const bool versus = players == 3, human_won = (winner & players) != 0;
    const auto elapsed = rd_word(c, stats.elapsed);
    auto add = [&](unsigned id, uint32_t amount) {
        add_game_counter(c, id, amount, stats.bad);
    };
    add(versus ? A::AUD_VSHUMF : A::AUD_VSCPUF, 1);
    if (!versus && !human_won) {
        if (rd_word(c, stats.starts)) {
            add(A::AUD_CREDLEN, rd_word(c, stats.played));
            add(A::AUD_CREDLENNUM, 1);
            wr_word(c, stats.played, 0);
            wr_word(c, stats.starts, 0);
        }
        add(A::AUD_CPUWIN, 1);
    }
    add(versus ? A::AUD_2PBTIME : human_won ? A::AUD_CPULOSETIME : A::AUD_CPUWINTIME, elapsed);
    const auto fastest = versus ? A::AUD_FASTHDH : human_won ? A::AUD_FASTHDC : A::AUD_FASTCDH;
    r[A0] = fastest;
    r[A1] = read_game_counter(c, fastest, stats.bad);
    if (!r[A1] || static_cast<int32_t>(elapsed) < static_cast<int32_t>(r[A1])) {
        r[A1] = elapsed;
        store_game_counter(c, fastest, elapsed, rd_word(c, stats.bad));
    }
    r[A0] = rd_word(c, stats.round);
    if (r[A0] == 3) return;

    auto record = [&](unsigned side, uint32_t wrestler) {
        r[A1] = side;
        r[A2] = wrestler;
        if (static_cast<int32_t>(wrestler) < 0) return;
        r[A2] = stats.wrestler_table + wrestler * 64 + ((players & (1u << side)) ? 0 : 32);
        add(rd_word(c, r[A2]), 1);
        r[A2] += 16;
        r[A0] = winner;
        const bool won = (winner & (1u << side)) != 0;
        c->z = !won;
        if (won) {
            add(rd_word(c, r[A2]), 1);
            r[A2] += 16;
        }
    };
    if (versus) {
        for (unsigned side : {0u,1u}) record(side, rd_word(c, stats.selected[side]));
    } else {
        const unsigned human = players & 1 ? 0 : 1;
        record(human, rd_word(c, stats.selected[human]));
        r[A14] = rd_word(c, stats.opponents);
        if (r[A14] == 1) {
            auto cpu = rd_long(c, rd_long(c, stats.ladder)) & 255;
            record(1 - human, cpu == 7 ? 8 : cpu);
        }
    }
}

void bind_match_results(const Symbols &s)
{
    result = {s("process_ptrs"),
              s("PSTATUS"),
              s("match_winner"),
              {s("p1winstreak"), s("p2winstreak")},
              {s("p1oldwinstreak"), s("p2oldwinstreak")},
              s("p1winstreakd"),
              {s("p1ws_award"), s("p2ws_award")},
              s("increment_wincount"),
              s("plyr_dmg_given"),
              s("mess_objid"),
              {s("pprompt_setup"), s("pct_damage_setup")},
              s("pprompt"),
              s("ydid_prompt"),
              s("pct_damage"),
              s("message_buffer"),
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
              s("no_pin_check")};
}

bool register_match_results(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_voice_queue(s);
    bind_text_render(s);
    bind_score_rows(s);
    stats = {s("match_start_time"), s("PCNT"), s("match_realtime"), s("royal_rumble"), s("match_winner"),
             s("PSTATUS"), s("PSTARTS"), s("THIS_GAME_TIME"), s("current_round"), s("NUM_OPPS"),
             s("CURRENT_LADDER"), s("wrestler_audits"), {s("index1"), s("index2")}, s("BAD_AUD")};
    bind_award_totals(s);
    bind_match_results(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {result.inc, [](gsp_t *c) { return increment_streaks(c) ? returns(c) : 1; }},
        {s("show_most_damage"), damage_summary},
        {result.min_wake, start_damage_wait},
        {result.button_wake, wait_damage},
        {s("game_interrupt"), challenger},
        {result.interrupt_wake, restart_after_challenger}};
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!register_native_entry(address, fn, "WRESTLE: match results")) {
            error = "cannot register match results";
            return false;
        }
    return true;
}
} // namespace wwf::game

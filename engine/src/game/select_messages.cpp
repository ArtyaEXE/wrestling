// SELECT.ASM: join and continue prompts, score qualification and entry into wrestler selection.
#include "game/high_scores.h"
#include "game/match_flow.h"
#include "game/cmos.h"
#include "game/text_render.h"
#include "game/announcer_queue.h"
#include "game/ladder_match.h"
#include "game/palette.h"
#include "game/mproc.h"
#include "game/select_navigation.h"
#include "game/objects.h"
#include "game/award_icons.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, die, status, old_status, info, waiting, message_id;
    uint32_t digits, yellow, insert, start;
    uint32_t auto_init, auto_string, counter, buyin, rr_loss;
    uint32_t processes, active, blow_out, game_over, no_pin;
    uint32_t match_round, timers, streaks, find_level[2], tables[2], entry[2], input[2];
    uint32_t clock, clock_digits, matches, howard;
    uint32_t wake_initials[2], wake_join[2], wake_active[2];
    uint32_t layouts[7][2], text[6], continue_layouts[3][2], continue_text[3];
    uint32_t buyin_layouts[4][2], buyin_texts[3];
} screen;
constexpr uint32_t kName = 0x140, kMugshots = 0x170, kCounter = 0x2f0;
native::Probe waiting("select: player not in yet: a tick"), joined("select: player joined"),
              switched("blink_rndper: a message switched");
struct { uint32_t red, white, list, to_white, to_red; } blink;

template<bool Red> int color_messages(gsp_t *c)
{
    const auto red = load_palette_color(c, blink.red);
    c->r[A9] = red;
    const auto white = load_palette_color(c, blink.white);
    const auto from = Red ? white : red, to = Red ? red : white;
    for (auto obj = rd_long(c, blink.list); obj; obj = rd_long(c, obj)) {
        c->r[A2] = rd_word(c, obj + eq::display::OPAL);
        if (gsp_sub(c, c->r[A2], from, 0)) continue;
        c->r[A2] = rd_word(c, obj + eq::display::OID);
        if (gsp_sub(c, c->r[A2], eq::game::TYPTEXT | eq::game::SUBMES1, 0) &&
            gsp_sub(c, c->r[A2], eq::game::TYPTEXT | eq::game::SUBMES2, 0)) continue;
        native::hit(switched);
        wr_word(c, obj + eq::display::OPAL, to);
    }
    c->r[A14] = 0;
    GSP_NZ(c, 0);
    c->v = 0;
    return sleep(c, screen.sleep, Red ? 4 : 7, Red ? blink.to_white : blink.to_red);
}

uint32_t prompt_id(gsp_t *c) { return (eq::game::TYPTEXT | eq::game::SUBOVRHED) + c->r[A10]; }

void blink_join_prompt(gsp_t *c)
{
    const auto address = c->r[A13] + kCounter;
    const auto remaining = gsp_sub(c, rd_word(c, address), 1, 0);
    wr_word(c, address, remaining);
    c->r[A0] = remaining;
    if (static_cast<int32_t>(remaining) > 0) return;
    wr_word(c, address, 22);
    const auto x = c->r[A8] + eq::display::OXPOS;
    c->r[A0] = rd_word(c, x);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    c->r[A0] ^= 0x1000;
    c->z = !c->r[A0];
    wr_word(c, x, c->r[A0]);
}

bool ensure_name(gsp_t *c)
{
    const auto address = c->r[A13] + kName;
    c->r[A8] = rd_long(c, address);
    if (!c->r[A8]) {
        if (!call_cpp<begin_table_object>(c, {{A0, rd_long(c, c->r[A9] + 0x80)}})) return false;
        wr_long(c, address, c->r[A8]);
    }
    return true;
}

bool prompt_line(gsp_t *c, const uint32_t (&layout)[2], uint32_t text)
{
    if (!call_cpp<setup_message>(c, {{A2, layout[c->r[A10] != 0]}})) return false;
    const auto id = prompt_id(c);
    wr_word(c, screen.message_id, id);
    return call_cpp<print_centered_text>(c, {{A0, id}, {A4, text}});
}

bool text_line(gsp_t *c, unsigned layout, unsigned text)
{
    return prompt_line(c, screen.layouts[layout], screen.text[text]);
}

// SELECT.ASM buyin_text: the continue/buy-in text. Free play prints three lines (the same wording as the
// free-play prompt above); a paid cabinet puts the continue price first and prints six.
bool buyin_line(gsp_t *c, uint32_t setup, uint32_t text)
{
    if (!call_cpp<setup_message>(c, {{A2, setup}})) return false;
    wr_word(c, screen.message_id, prompt_id(c));
    return call_cpp<print_centered_text>(c, {{A4, text}});
}

bool draw_buyin_text(gsp_t *c)
{
    const auto arg = c->r[A10];
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJFREPL}})) return false;
    if (c->r[A0] != 0) {
        return buyin_line(c, screen.continue_layouts[0][arg != 0], screen.continue_text[0]) &&
               buyin_line(c, screen.continue_layouts[1][arg != 0], screen.continue_text[1]) &&
               buyin_line(c, arg ? screen.continue_layouts[2][1] : screen.buyin_layouts[3][0],
                          screen.continue_text[2]);
    }
    push_word(c, c->r[A8]);
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJCCONT}})) return false;
    const auto cost = c->r[A0];
    const auto digit = static_cast<int32_t>(cost) < 10 ? cost : 9u;
    uint32_t x = 0x00320000u;
    if (cost == 1) x = 0x00360000u;
    if (arg) {
        x = 0x01220000u;
        if (cost == 1) x = 0x01260000u;
    }
    if (!call_cpp<begin_palette_object>(c, {{A0, x}, {A1, 0x006E0000u},
                                            {A2, rd_long(c, screen.digits + digit * 32)}, {A3, 0x130u},
                                            {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL}, {A5, prompt_id(c)},
                                            {A6, 0}, {A7, 0}, {B0, screen.yellow}})) return false;
    c->r[A8] = pop_word(c);
    const auto line = [&](const uint32_t (&layout)[2], uint32_t text) {
        return buyin_line(c, layout[arg != 0], text);
    };
    if (!call_cpp<setup_message>(c, {{A2, screen.buyin_layouts[0][arg != 0]}})) return false;
    wr_word(c, screen.message_id, prompt_id(c));
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJCCONT}})) return false;
    if (!call_cpp<print_centered_text>(c, {{A4, c->r[A0] == 1 ? screen.buyin_texts[1] : screen.buyin_texts[0]}}))
        return false;
    return line(screen.buyin_layouts[1], screen.buyin_texts[2]) &&
           line(screen.buyin_layouts[2], screen.continue_text[1]) &&
           line(screen.buyin_layouts[3], screen.continue_text[2]);
}

int check_credit(gsp_t *c, bool continuing);

int show_join_text(gsp_t *c)
{
    if (!ensure_name(c) || !call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJFREPL}})) return 1;
    if (c->r[A0] != 0) {
        if (!text_line(c, 0, 0) || !text_line(c, 1, 1) || !text_line(c, 2, 2)) return 1;
    } else {
        const auto name = c->r[A8];
        if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJCSTRT}}, 2)) return 1;
        const auto cost = c->r[A0];
        const auto digit = static_cast<int32_t>(cost) < 10 ? cost : 9u;
        const uint32_t x = (c->r[A10] ? 0x122u : 50u) + (cost == 1 ? 4u : 0u);
        if (!call_cpp<begin_palette_object>(c, {{A0, x << 16}, {A1, 110u << 16}, {A2, rd_long(c, screen.digits + digit * 32)},
                  {A3, 304}, {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL}, {A5, prompt_id(c)}, {A6, 0}, {A7, 0},
                  {B0, screen.yellow}}, 2)) return 1;
        c->r[A8] = name;
        if (!call_cpp<setup_message>(c, {{A2, screen.layouts[3][c->r[A10] != 0]}})) return 1;
        wr_word(c, screen.message_id, prompt_id(c));
        if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJCSTRT}}) ||
            !call_cpp<print_centered_text>(c, {{A4, screen.text[c->r[A0] == 1 ? 4 : 3]}}) ||
            !text_line(c, 4, 5) || !text_line(c, 5, 1) || !text_line(c, 6, 2)) return 1;
    }
    return check_credit(c, false);
}

int check_credit(gsp_t *c, bool continuing)
{
    bool short_of_credits = false;
    if (!(continuing ? call_cpp<can_continue_short>(c, {}, 1, &short_of_credits)
                     : call_cpp<can_start_short>(c, {}, 1, &short_of_credits))) return 1;
    if (!call_cpp<replace_sprite_image>(c, {{A0, short_of_credits ? screen.insert : screen.start}, {A8, rd_long(c, c->r[A13] + kName)}})) return 1;
    const auto player = c->r[A10], mask = 1u << player;
    if (continuing && !(rd_word(c, screen.old_status) & mask) && !(rd_word(c, screen.status) & mask)) {
        if (!call_cpp<clear_icon_total>(c, {{A8, player}}) || !call_cpp<delete_bonus_icons>(c)) return 1;
        if (!rd_word(c, screen.status)) {
            if (!rd_word(c, screen.rr_loss) || !rd_word(c, screen.processes)) {
                c->r[A0] = 0;
                set_program_counter(c, screen.game_over); // do_game_over takes ownership of this process.
                return start_game_over(c);
            }
            wr_word(c, screen.active, rd_word(c, screen.active) | (player + 1));
        }
        delete_objects_by_id(c, prompt_id(c));
        if (rd_word(c, screen.active)) return show_join_text(c);
        c->r[A0] = 1;
        wr_word(c, screen.blow_out, c->r[A0]);
        return die(c, screen.die);
    }
    return sleep(c, screen.sleep, 1, screen.wake_join[continuing]);
}

template<bool Continuing> int poll_join(gsp_t *c)
{
    native::hit(waiting);
    blink_join_prompt(c);
    if (!(rd_word(c, screen.status) & (1u << c->r[A10]))) return check_credit(c, Continuing);
    native::hit(joined);
    const auto x = c->r[A8] + eq::display::OXPOS;
    wr_word(c, x, rd_word(c, x) & 0x1ff);
    delete_objects_by_id(c, prompt_id(c));
    return sleep(c, screen.sleep, 1, screen.wake_active[Continuing]);
}

bool has_process(gsp_t *c, uint32_t id)
{
    return find_other_process(c, id, ~0u) != 0;
}

// HSTD's pin_speed_check and winstreak_check only create a process and return by A12.
// The new process inherits A8-A11. Six words on the system stack belong to the parent.
bool qualify_initials(gsp_t *c, bool active)
{
    const auto player = c->r[A10];
    c->r[A8] = player;
    uint32_t score;
    if (active) {
        if (player >= 2 || rd_word(c, screen.match_round) == 3) return true;
        score = rd_long(c, screen.timers + player * 32);
        if (static_cast<int32_t>(score) <= 0) return true;
    } else score = rd_word(c, screen.streaks + player * 16);
    const auto delay = c->r[A6], moves = c->r[A7], old_a9 = c->r[A9], old_a11 = c->r[A11];
    const auto audit = active ? eq::audit::AUD_PINSPEED : eq::audit::AUD_WINSTREAK;
    c->r[A3] = audit;
    c->r[A5] = screen.tables[active];
    c->r[A7] = screen.input[active];
    c->r[A9] = score;
    c->r[A10] = screen.entry[active];
    c->r[A11] = screen.find_level[active];
    if (!create_score_input(c,7)) return false;
    c->r[A6] = delay;
    c->r[A7] = moves;
    c->r[A9] = old_a9;
    c->r[A10] = player;
    c->r[A11] = old_a11;
    return true;
}

int begin_grid(gsp_t *c)
{
    const auto player = c->r[A10];
    if (rd_word(c, screen.waiting) == ~(player)) wr_word(c, screen.waiting, 60);
    if (!has_process(c, eq::game::CLOCK_PID)) {
        if (c->stop || !call_cpp<create_process>(c, {{A1, eq::game::CLOCK_PID}, {A7, screen.clock}}, 2)) return 1;
        c->r[A10] = c->r[A0];
        if (!call_cpp<create_process>(c, {{A1, 0}, {A7, screen.clock_digits}}, 2)) return 1;
        c->r[A10] = player;
    }
    if (!ensure_name(c)) return 1;
    if (!rd_word(c, screen.howard)) {
        bool announce = true, first = true;
        if (rd_word(c, screen.matches)) {
            announce = roll_chance(c, 100);
            first = static_cast<int32_t>(c->r[A0] - 50) < 0;
        }
        if (announce) {
            if (first) {
                for (auto clip : {0x1fbu, 0x1fcu, 0x1fdu})
                    if (!call_cpp<add_voice>(c, {{A0, clip}})) return 1;
            } else if (!call_cpp<add_voice>(c, {{A0, 0x1ff}})) return 1;
            wr_word(c, screen.howard, 1);
        }
    }
    wr_word(c, screen.active, rd_word(c, screen.active) | (player + 1));
    c->r[A11] = rd_word(c, c->r[A9] + 0x40);
    for (unsigned i = 0; i < 8; ++i) wr_long(c, c->r[A13] + kMugshots + 32 * i, 0);
    for (unsigned i = 0; i < 2; ++i) {
        if (!call_cpp<begin_table_object>(c, {{A0, rd_long(c, c->r[A9] + i * 32)}})) return 1;
        wr_long(c, c->r[A13] + 0x100 + i * 32, c->r[A8]);
    }
    return display_initial_selection(c);
}

template<bool Active> int wait_initials(gsp_t *c, bool resume = false)
{
    if (select_initials_pending(c, resume))
        return sleep(c, screen.sleep, 1, screen.wake_initials[Active]);
    if (c->stop) return 1;
    if constexpr (Active) return begin_grid(c);
    if (rd_word(c, screen.auto_init)) {
        if (!call_cpp<print_message>(c, {{A2, screen.auto_string}})) return 1;
        wr_word(c, screen.auto_init, 0);
    }
    if (!call_cpp<draw_bonus_icons>(c) ||
        !call_cpp<begin_table_object>(c, {{A0, rd_long(c, c->r[A9] + 0x80)}})) return 1;
    wr_long(c, c->r[A13] + kName, c->r[A8]);
    if (!create(c, 0, screen.counter)) return 1;
    {
        Frame prompt(c);
        if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJFREPL}})) return 1;
        if (c->r[A0] != 0) {
            for (unsigned line = 0; line < 3; ++line)
                if (!prompt_line(c, screen.continue_layouts[line], screen.continue_text[line])) return 1;
        } else if (!jump(c, screen.buyin)) return 1;
    }
    return check_credit(c, true);
}

int enter_active(gsp_t *c)
{
    if (!rd_word(c, screen.no_pin)) {
        if (!final_ladder_match(c)) {
            if (!qualify_initials(c, true)) return 1;
            if (has_process(c, eq::game::HI_INPUT_PID + c->r[A10])) wr_word(c, screen.waiting, ~c->r[A10]);
        }
    }
    return wait_initials<true>(c);
}

int player_cursor(gsp_t *c)
{
    const auto player = c->r[A10], mask = 1u << (player & 31);
    c->r[A9] = rd_long(c, screen.info + player * 32);
    wr_word(c, rd_long(c, c->r[A9] + 0xc0), ~0u);
    wr_word(c, c->r[A13] + kSelectDestination, ~0u);
    wr_long(c, c->r[A13] + kName, 0);
    wr_word(c, c->r[A13] + kCounter, 30);
    if (rd_word(c, screen.status) & mask) return enter_active(c);
    if (!(rd_word(c, screen.old_status) & mask)) return show_join_text(c);
    return qualify_initials(c, false) ? wait_initials<false>(c) : 1;
}
} // namespace

// HSTD::create_initial_input publishes the score table and handlers in the new process.
namespace {
void write_score_input(gsp_t *c, uint32_t child, const ScoreInput &input)
{
    wr_long(c, child + 0x150, input.table);
    wr_word(c, child + 0x140, input.player);
    wr_long(c, child + 0x170, input.enter_initials);
    wr_long(c, child + 0x190, input.lowest_score);
    wr_word(c, child + 0x1b0, input.audit);
}
}

bool create_score_input(gsp_t *c, unsigned depth)
{
    auto &r = c->r;
    if (!call_cpp<create_process>(c,{{A1,eq::game::HI_INPUT_PID+r[A8]}},depth)) return false;
    write_score_input(c, r[A0], {r[A8], r[A9], r[A5], r[A3], r[A7], r[A10], r[A11]});
    return true;
}

bool create_score_input(gsp_t *c, const ScoreInput &input)
{
    auto &r = c->r;
    // Score and player are inherited by the child's saved process context.
    r[A8] = input.player;
    r[A9] = input.score;
    r[A10] = input.enter_initials;
    r[A11] = input.lowest_score;
    r[A7] = input.wake;
    r[A5] = input.table;
    r[A3] = input.audit;
    if (!owns_process_frame(c) || !can_create_process(c, input.wake)) return create_score_input(c);
    if (!create(c, eq::game::HI_INPUT_PID + input.player, input.wake)) return false;
    write_score_input(c, r[A0], input);
    return true;
}

bool qualify_pin_time(gsp_t *c) { return qualify_initials(c, true); }

bool select_initials_pending(gsp_t *c, bool resume)
{
    const auto id = eq::game::HI_INPUT_PID + c->r[A10];
    if (resume && !has_process(c, eq::game::CYCPID)) {
        if (c->stop || !has_process(c, id)) return false;
        const auto object = c->r[A8], info = c->r[A9], player = c->r[A10];
        if (!call_cpp<cycle_colours>(c, {}, 4)) return false;
        c->r[A8] = object;
        c->r[A9] = info;
        c->r[A10] = player;
    }
    return has_process(c, id);
}

bool register_select_messages(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_score_tables(s);
    bind_award_totals(s);
    bind_voice_queue(s);
    bind_ladder_match(s);
    bind_random(s);
    bind_palette_allocation(s);
    bind_process_lists(s);
    bind_bonus_icons(s);
    bind_text_render(s);
    screen = {s("PRCSLP"), s("SUCIDE"), s("PSTATUS"), s("OLD_PSTATUS"), s("__blk260#info"),
              s("are_we_waiting_f"), s("mess_objid"),
              s("digits_tbl"), s("FNT9YEL_P"),
              s("WF_INSERT"), s("WF_START"),
              s("auto_init"), s("auto_str"), s("buyin_counter"), s("buyin_text"),
              s("rr_loss"), s("cursor_procs"), s("active_flag"), s("blow_out"), s("do_game_over"),
              s("no_pin_check"), s("current_round"), s("MATCH_TIMERS"), s("p1oldwinstreak"),
              {s("FIND_HIGH_TABLE_LEVEL"), s("FIND_LOW_TABLE_LEVEL")}, {s("STREAK_TAB"), s("PIN_SPEED_TAB")},
              {s("enter_initials_streak"), s("enter_initials_top_20")}, {s("do_entry"), s("do_entry_time")},
              s("select_clock"), s("clock_digits"), s("total_matches"), s("DONE_HOWARD"),
              {s("SELECT::are_we_waiting.wake"), s("SELECT::are_we_waiting2.wake")},
              {s("SELECT::__blk260.start_waitloop.wake1"), s("SELECT::__blk260.okz.wake1")},
              {s("SELECT::__blk260.start_waitloop.wake2"), s("SELECT::__blk260.okz.wake2")},
              {{s("__blk260#ln0_setup"), s("__blk260#ln0_setupb")}, {s("__blk260#ln1_setup"), s("__blk260#ln1_setupb")},
               {s("__blk260#ln2_setup"), s("__blk260#ln2_setupb")}, {s("__blk260#ln3_setup"), s("__blk260#ln3_setupb")},
               {s("__blk260#ln4_setup"), s("__blk260#ln4_setupb")}, {s("__blk260#ln1_setupx"), s("__blk260#ln1_setupxb")},
               {s("__blk260#ln2_setupx"), s("__blk260#ln2_setupxb")}},
              {s("__blk260#str_text0"), s("__blk260#str_text"), s("__blk260#str_text2"), s("__blk260#str_text3"),
               s("__blk260#str_text3b"), s("__blk260#str_text4")},
              {{s("__blk370#ln0_setup"), s("__blk370#ln0_setupb")}, {s("__blk370#ln1_setup"), s("__blk370#ln1_setupb")},
               {s("__blk370#ln2_setup"), s("__blk370#ln2_setupb")}},
              {s("__blk370#str_text0"), s("__blk370#str_text"), s("__blk370#str_text2")},
              {{s("__blk370#ln3_setup"), s("__blk370#ln3_setupb")}, {s("__blk370#ln4_setup"), s("__blk370#ln4_setupb")},
               {s("__blk370#ln1_setupx"), s("__blk370#ln1_setupxb")}, {s("__blk370#ln2_setupx"), s("__blk370#ln2_setupxb")}},
              {s("__blk370#str_text3"), s("__blk370#str_text3b"), s("__blk370#str_text4")}};
    blink = {s("FNT9RED_P"), s("FNT9WHT_P"), s("OBJLST"), s("SELECT::__blk260.x.wake"), s("SELECT::__blk260.x2.wake")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("player_cursor"), player_cursor}, {screen.wake_active[0], enter_active}, {screen.wake_active[1], enter_active},
        {screen.wake_join[0], poll_join<false>}, {screen.wake_join[1], poll_join<true>},
        {screen.wake_initials[0], [](gsp_t *c){ return wait_initials<false>(c, true); }}, {screen.wake_initials[1], [](gsp_t *c){ return wait_initials<true>(c, true); }},
        {s("blink_rndper"), color_messages<true>}, {blink.to_red, color_messages<true>}, {blink.to_white, color_messages<false>},
        {screen.buyin, [](gsp_t *c) { return draw_buyin_text(c) ? returns(c) : 1; }}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : entries) {
        if (!register_native_entry(addr, fn, "select: player and messages")) {
            error = "cannot register selection process";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

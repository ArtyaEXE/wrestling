// WRESTLE2.ASM: assemble the match roster and replace eliminated wrestlers.
#include "game/fighter_motion.h"
#include "game/match_roster.h"
#include "game/lifebar.h"
#include "game/announcer_queue.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "game/progress_ladder.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace M = eq::mproc;
namespace G = eq::game;
namespace D = eq::display;
template<bool (*Routine)(gsp_t *)>
int entry(gsp_t *c) { return Routine(c) ? returns(c) : 1; }

struct {
    uint32_t status, buddy, prefs, players, palettes, team_palettes, active, moves, animations, positions, left;
    uint32_t first, second, winner, streak, speech;
    uint32_t count, counter, label, eight, digits, yellow, sleeper, wake, delete_and_die;
    uint32_t after_label, after_digit, after_image, after_remove;
} roster;

// Pool and image diagnostics record the caller address from the game stack.
template<bool (*Routine)(gsp_t *)>
bool counter_call(gsp_t *c, uint32_t caller)
{
    push_word(c, caller);
    if (!Routine(c)) return false;
    pop_word(c);
    return true;
}

} // namespace

bool choose_buddies(gsp_t *c)
{
    auto &r = c->r;
    r[A7] = 1u << (rd_word(c, roster.first) & 31);
    r[A7] |= 1u << (rd_word(c, roster.second) & 31);
    r[A8] = 0;
    r[A14] = r[A7];
    for (r[A0] = 8; r[A0]; --r[A0]) {
        const auto bits = r[A14];
        r[A14] = gsp_srl(c, r[A14], 1);
        if (bits & 1) r[A8] = gsp_add(c, r[A8], 1, 0);
    }
    {
        const Frame f(c);
        choose_available_wrestler(c);
    }
    save_register(c, r[A0]);
    r[A8] = gsp_add(c, r[A8], 1, 0);
    r[A14] = gsp_sll(c, 1, r[A0]);
    r[A7] |= r[A14];
    c->z = r[A7] == 0;
    {
        const Frame f(c);
        choose_available_wrestler(c);
    }
    r[A1] = restore_register(c);
    return true;
}

bool loser_voice(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, roster.status);
    if (gsp_sub(c, r[A14], 3, 0)) return true;
    const auto loser = (~rd_word(c, roster.winner) & 3u) - 1;
    r[A1] = rd_word(c, gsp_add(c, loser << 4, roster.streak, 0));
    set_result_flags(c, r[A1]);
    if (!r[A1]) return true;
    draw_zero_to(c, 2);
    r[A0] = rd_word(c, gsp_add(c, r[A0] << 4, roster.speech, 0));
    set_result_flags(c, r[A0]);
    return call_cpp<add_voice>(c);
}

namespace {
int wait_for_count(gsp_t *c)
{
    constexpr unsigned ticks = 0x7fff;
    set_result_flags(c, ticks);
    return sleep(c, roster.sleeper, ticks, roster.wake);
}

int update_counter(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, roster.count);
    if (!r[A14]) {
        r[A0] = 0;
        c->z = 1;
        wr_long(c, roster.counter, 0);
        if (!remove_foreground_object(c, r[A8], 1, roster.after_remove)) return 1;
        r[A8] = r[A10];
        set_result_flags(c, r[A8]);
        return die(c, roster.delete_and_die);
    }
    if (gsp_sub(c, r[A14], r[A9], 0)) {
        r[A9] = r[A14];
        r[A0] = rd_long(c, gsp_add(c, r[A9] << 5, roster.digits, 0));
        r[A1] = rd_word(c, r[A8] + D::OCTRL);
        set_result_flags(c, r[A1]);
        if (!counter_call<change_image>(c, roster.after_image)) return 1;
    }
    return wait_for_count(c);
}

int start_counter(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, roster.count, r[A9] = 8);
    r[A14] = rd_word(c, roster.status);
    r[A11] = r[A14] != 3 && (r[A14] & 2) ? 0x11au << 16 : 0;
    auto create_part = [&](uint32_t x, uint32_t image, uint32_t caller) {
        r[A0] = gsp_sub(c, x << 16, r[A11], 0);
        r[B0] = roster.yellow;
        set_result_flags(c, r[B0]);
        r[A1] = 0x32u << 16;
        r[A2] = image;
        r[A3] = 9;
        r[A4] = eq::sys::DMAWNZ | D::M_SCRNREL;
        r[A5] = G::TYPWCCOUNT;
        r[A6] = r[A7] = 0;
        return counter_call<begin_palette_object>(c, caller);
    };
    if (!create_part(0x126, roster.label, roster.after_label)) return 1;
    r[A10] = r[A8];
    if (!create_part(0x17e, roster.eight, roster.after_digit)) return 1;
    return wait_for_count(c);
}
}

bool choose_wrestler_palette(gsp_t *c)
{
    auto &r = c->r;
    const auto character = fighter_word(c, r[A13], FighterWord::character);
    if (rd_word(c, roster.status) == 3) {
        if (rd_word(c, roster.buddy)) {
            // The buddy table has no palette in the spare slot. Use Doink for that slot.
            const auto index = character == 7 ? 6 : character;
            const auto side = fighter_word(c, r[A13], FighterWord::team);
            r[A0] = gsp_add(c, index * 64 + side * 32, roster.team_palettes, 0);
            r[B0] = r[A14] = rd_long(c, r[A0]);
            set_result_flags(c, r[B0]);
            return true;
        }
        r[A2] = r[A14] = 0;
        r[A0] = roster.players;
        for (;;) {
            r[A3] = wrestler_at_slot(c, r[A0]);
            r[A0] += 32;
            if (!r[A3]) break;
            r[A4] = fighter_word(c, r[A3], FighterWord::roster_slot);
            if (r[A4] == 0) r[A2] = fighter_word(c, r[A3], FighterWord::character);
            if (r[A4] == 1) r[A14] = fighter_word(c, r[A3], FighterWord::character);
        }
        if (static_cast<int32_t>(r[A14]) >= 0 && r[A14] == r[A2]) {
            const auto preference = rd_word(c, roster.prefs);
            wr_word(c, roster.prefs + 16, preference == 7 ? 2 : preference);
        }
    }
    const auto slot = fighter_word(c, r[A13], FighterWord::roster_slot);
    r[A4] = slot < 2 ? rd_word(c, roster.prefs + slot * 16) : 0;
    r[A0] = roster.players;
    r[A1] = character;
    // A drone Doink after slot two checks only the two human slots.
    r[A2] = slot > 2 && character == eq::sound_h::W_DOINK ? 2 : slot;
    for (; r[A2]; --r[A2]) {
        r[A3] = wrestler_at_slot(c, r[A0]);
        r[A0] += 32;
        if (r[A3] && fighter_word(c, r[A3], FighterWord::character) == character) ++r[A4];
    }
    r[A1] *= 256;
    r[A4] = gsp_add(c, r[A1] + (r[A4] & 7) * 32, roster.palettes, 0);
    r[B0] = r[A14] = rd_long(c, r[A4]);
    set_result_flags(c, r[B0]);
    return true;
}

bool init_special_moves(gsp_t *c)
{
    auto &r = c->r;
    const auto character = fighter_word(c, r[A13], FighterWord::character);
    r[A2] = rd_long(c, gsp_add(c, character << 5, roster.moves, 0));
    set_result_flags(c, r[A2]);
    if (!r[A2]) return true;
    for (;;) {
        r[A7] = rd_long(c, r[A2]);
        r[A2] += 32;
        set_result_flags(c, r[A7]);
        if (!r[A7]) return true;
        r[A8] = r[A13];
        set_result_flags(c, r[A8]);
        if (!call_cpp<insert_process_before>(c, {{A1, G::SMOVE_PID}})) return false;
        wr_long(c, r[A0] + P::SM_RESET_ADDRESS, process_wake_address(c, r[A0]));
    }
}

bool kill_special_moves(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A2]);
    save_register(c, r[A3]);
    r[A3] = rd_long(c, roster.active);
    while ((r[A2] = r[A3]) != 0) {
        r[A3] = rd_long(c, r[A2]);
        r[A14] = read_process_id(c, r[A2]);
        if (gsp_sub(c, r[A14], G::SMOVE_PID, 0)) continue;
        r[A14] = rd_long(c, r[A2] + M::PA8);
        if (gsp_sub(c, r[A13], r[A14], 0)) continue;
        if (!call_cpp<remove_process>(c, {{A0, r[A2]}})) return false;
    }
    r[A3] = restore_register(c);
    r[A2] = restore_register(c);
    return true;
}

bool replace_wrestler(gsp_t *c)
{
    auto &r = c->r;
    const auto p = r[A13];
    set_fighter_word(c, p, FighterWord::character, rd_word(c, p + P::NEW_WRESTLERNUM));
    if (!call_cpp<init_special_moves>(c) || !call_cpp<choose_wrestler_palette>(c)) return false;
    set_result_flags(c, r[B0]);
    const auto color = load_palette_color(c, r[B0]);
    wr_word(c, p + P::OBJ_PAL, color);
    wr_word(c, p + P::MY_PAL, color);
    r[A1] = rd_long(c, p + P::OBJ_BASE) + 32; // Skip the shadow.
    for (r[A9] = G::MAX_PIECES - 1; r[A9]; --r[A9]) {
        r[A8] = rd_long(c, r[A1]);
        r[A1] += 32;
        wr_word(c, r[A8] + D::OPAL, color);
    }
    set_fighter_word(c, p, FighterWord::mode, r[A14] = P::MODE_NORMAL);
    r[A9] = gsp_add(c, fighter_word(c, p, FighterWord::character) * 64, roster.animations, 0);
    r[A0] = rd_long(c, r[A9]);
    r[A9] += 32;
    set_result_flags(c, r[A0]);
    if (!call_cpp<change_anim1a>(c)) return false;
    r[A0] = rd_long(c, r[A9]);
    set_result_flags(c, r[A0]);
    if (!call_cpp<change_anim2a>(c)) return false;
    wr_long(c, p + P::STATUS_FLAGS, r[A14] = 0);
    c->z = 1;
    if (!call_cpp<init_wrestler_life>(c)) return false;
    wr_word(c, p + P::I_WILL_DIE, r[A14] = 0);

    for (r[A0] = roster.positions; ; r[A0] = gsp_add(c, r[A0], 64, 0)) {
        r[A14] = rd_word(c, r[A0] + 64);
        set_result_flags(c, r[A14]);
        if (static_cast<int32_t>(r[A14]) < 0) break; // Last position is unconditional.
        r[A1] = rd_word(c, r[A0]);
        r[A14] = gsp_sub(c, gsp_sra(c, rd_long(c, roster.left), 16), 30, 0);
        gsp_sub(c, r[A1], r[A14], 0);
        if (static_cast<int32_t>(r[A1]) <= static_cast<int32_t>(r[A14])) break;
        r[A14] = gsp_add(c, r[A14], 460, 0);
        gsp_sub(c, r[A1], r[A14], 0);
        if (static_cast<int32_t>(r[A1]) >= static_cast<int32_t>(r[A14])) break;
    }
    wr_word(c, p + P::OBJ_XPOSINT, rd_word(c, r[A0]));
    wr_word(c, p + P::OBJ_ZPOSINT, rd_word(c, r[A0] + 16));
    const auto y = rd_word(c, r[A0] + 32);
    wr_word(c, p + P::OBJ_YPOSINT, y);
    set_fighter_word(c, p, FighterWord::ground_height, y);
    set_fighter_word(c, p, FighterWord::ring_level, rd_word(c, r[A0] + 48));
    r[A14] = 0;
    c->z = 1;
    for (auto velocity : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL}) wr_long(c, p + velocity, 0);
    return true;
}

bool replace_arena_zombie(gsp_t *c, uint32_t fighter)
{
    const ActorFrame actor(c, fighter, 1);
    c->r[A0] = 1;
    return replace_wrestler(c);
}

void bind_match_roster(const Symbols &s)
{
    bind_process_lists(s);
    bind_object_lists(s);
    bind_wrestler_life(s);
    bind_voice_queue(s);
    bind_random(s);
    roster = {s("PSTATUS"), s("buddy_mode_on"), s("player_pal_pref"), s("process_ptrs"),
              s("__blk356#wrestler_pal_table"), s("__blk356#buddy_mode_pals"), s("ACTIVE"),
              s("__blk435#special_moves"), s("__blk405#init_anims"), s("__blk405#init_positions"), s("WORLDTLX"),
              s("index1"), s("index2"), s("match_winner"),
              s("p1oldwinstreak"), s("__blk481#speech"), s("wrestler_count"), s("wrestler_count_proc"),
              s("remaining"), s("WSF10_8"), s("__blk459#digit10_tbl"), s("WSF_Y_P"), s("PRCSLP"),
              s("WRESTLE2::__blk459.wc_loop.wake"), s("DELOBJDIE"),
              s("WRESTLE2::__blk459#no_adj.after_beginobjp.1"), s("WRESTLE2::__blk459#no_adj.after_beginobjp.2"),
              s("WRESTLE2::__blk459#wc_loop.after_change_image"), s("WRESTLE2::__blk459#wc_exit.after_delobja8")};
}

bool register_match_roster(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_match_roster(s);
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {s("choose_pal"), entry<choose_wrestler_palette>}, {s("init_smoves"), entry<init_special_moves>},
        {s("kill_smove_procs"), entry<kill_special_moves>}, {s("change_wrestler"), entry<replace_wrestler>},
        {s("choose_buddies"), entry<choose_buddies>}, {s("loser_snd"), entry<loser_voice>},
        {s("wrestler_counter"), start_counter}, {roster.wake, update_counter}
    };
    if (!error.empty()) return false;
    for (const auto &[pc, fn] : entries)
        if (!register_native_entry(pc, fn, "WRESTLE2: match roster")) { error = "cannot register match roster"; return false; }
    return true;
}
}

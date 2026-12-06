// The wrestlers' own control code (BAM.ASM ... YOKO.ASM move_<name>) and their simple mode handlers, rewritten in C++.
//
// Each fighter checks secret inputs first, then runs the action for the current mode.
// The generated tables identify idle modes, shared handlers and generated moves.
//
// The registers are the original's (A8, A11 are the process's locals): the code works in the machine's.
#include "game/fighter_motion.h"
#include "game/match_roster.h"
#include "game/match_setup.h"
#include "game/mproc.h"
#include "game/move_dispatch.h"
#include "game/sound_effects.h"
#include "game/ladder_match.h"
#include "game/lifebar.h"
#include "game/round_reset.h"
#include <string>
#include <tuple>
#include <vector>

#include "game/game.h"
#include "game/climb.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace N = eq::anim;
namespace D = eq::display;
namespace R = eq::ring;
namespace S = eq::sound_h;

constexpr uint32_t kZdrift2 = 0x58000, kXdrift = 0x30000;  // mode_inair2: #ZDRIFT2_VAL, #XDRIFT_VAL
constexpr uint32_t kPuppetTimeout = 2 * D::TSEC;           // mode_puppet: #timeout_val
constexpr uint32_t kBuckoffPresses = 50;

struct W;
using Handler = bool (*)(gsp_t *, const W &);

struct W {
    const char *module, *prefix, *move_name, *secret_name;
    uint32_t wsnd;     // its W_ number in the sound tables
    bool clear_hits;   // DOINK: mode_block clears CONSECUTIVE_HITS first
    // resolved
    uint32_t move, secret_moves, push_anim, run2_anim;
    const FighterModeRoutes *mode_routes;
    const BlockActions *block_actions;
};
W ws[] = {
    {"BAM", "bam", "move_bam", "bam_secret_moves", S::W_BAMBAM, false},
    {"BRET", "hrt", "move_bret", "bret_secret_moves", S::W_BRET, false},
    {"DOINK", "dnk", "move_doink", "doink_secret_moves", S::W_DOINK, true},
    {"LEX", "lex", "move_lex", "lex_secret_moves", S::W_LUGER, false},
    {"RAZOR", "rzr", "move_razor", "razor_secret_moves", S::W_RAZOR, false},
    {"SHAWN", "shn", "move_shawn", "shn_secret_moves", S::W_SHAWN, false},
    {"TAKER", "und", "move_taker", "und_secret_moves", S::W_TAKER, false},
    {"YOKO", "yok", "move_yoko", "yok_secret_moves", S::W_YOKO, false},
};

std::array<const W *, std::size(ws) + 1> fighters_by_character{};

struct Addr {
    uint32_t pcnt, stand_tbl, royal_rumble, p1rounds,
        p2rounds, in_finish_move, finish_completed, worldtlx, start_run_anim, run_speeds;
    uint32_t puppet, inair2, dead, roster_dispatch;
} A;

struct {
    uint32_t animation_table, hit_ground, players, message, announcer_wait;
} pin_escape;

using native::Probe;
using native::hit;
Probe p_move("moves (C++): move_<wrestler>"), p_rets("moves (C++): empty handler (RETS)"),
    p_called("moves (C++): other handler (called)"), p_att("moves (C++): mode_attached"),
    p_att_off("moves (C++): mode_attached: let go: mode_normal"), p_wait("moves (C++): mode_waitanim"),
    p_wait_end("moves (C++): mode_waitanim: animation over: CODE_ADDR"), p_master("moves (C++): mode_master"),
    p_bounce("moves (C++): mode_bouncing"), p_bounce_end("moves (C++): mode_bouncing: bounce over, run back"),
    p_block("moves (C++): mode_block"), p_block_long("moves (C++): mode_block: held 160 ticks"),
    p_block_opp("moves (C++): mode_block: he blocks too, close"),
    p_punchblock("moves (C++): mode_block: push him off (#punchblock)"),
    p_block_button("moves (C++): mode_block: a button"),
    p_block_release("moves (C++): mode_block: block let go: mode_normal"),
    p_pp("moves (C++): mode_puppet"), p_pp_held("moves (C++): mode_puppet: held by him"),
    p_pp_new("moves (C++): mode_puppet: new arrival"), p_pp_timeout("moves (C++): mode_puppet: let go too long"),
    p_pp_face("moves (C++): mode_puppet: stand up facing down"), p_ia2("moves (C++): mode_inair2"),
    p_ia2_z("moves (C++): mode_inair2: z drift"), p_ia2_x("moves (C++): mode_inair2: x drift"),
    p_dd("moves (C++): mode_dead"), p_dd_decided("moves (C++): mode_dead: buck off decided already"),
    p_dd_count("moves (C++): mode_dead: count presses"), p_dd_no("moves (C++): mode_dead: no buck off"),
    p_dd_yes("moves (C++): mode_dead: may buck off"), p_dd_8on1("moves (C++): mode_dead: 8-on-1"),
    p_dd_buck("moves (C++): mode_dead: 50 presses: buck off"), p_dd_zombie("moves (C++): mode_dead: zombie"),
    p_dd_zombie_change("moves (C++): mode_dead: zombie replaced"),
    p_dd_zombie_run("moves (C++): mode_dead: zombie runs off"), p_dd_run_left("moves (C++): mode_dead: zombie runs left");

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }
uint32_t my(gsp_t *c, uint32_t field) { return rd_word(c, c->r[A13] + field); }
void set_my(gsp_t *c, uint32_t field, uint32_t v) { wr_word(c, c->r[A13] + field, v); }

// SETMODE (MACROS.H): the mode, unless dead. A0 kept (PUSH / PULL).
void setmode(gsp_t *c, uint32_t mode)
{
    if (fighter_word(c, c->r[A13], FighterWord::mode) != P::MODE_DEAD) set_fighter_word(c, c->r[A13], FighterWord::mode, mode);
}

// CALLA change_anim1a: A0 the script.
bool anim1a(gsp_t *c, uint32_t script)
{
    c->r[A0] = script;
    const Frame f(c);
    return change_anim1a(c);
}

// Held by someone (attached to him): follow him; once he lets go, mode normal.
bool mode_attached(gsp_t *c, const W &)
{
    hit(p_att);
    if (follow_holder(c, c->r[A13])) return true;
    hit(p_att_off);
    set_grapple_partner(c, c->r[A13], c->r[A0] = 0);
    setmode(c, P::MODE_NORMAL);
    set_my(c, P::ANIMODE, c->r[A0] = N::MODE_NORMAL);
    return true;
}

// Waiting for an animation: perform the queued action when it ends.
bool mode_waitanim(gsp_t *c, const W &)
{
    hit(p_wait);
    if (!(((c->r[A0] = my(c, P::ANIMODE)) >> N::MODE_END_BIT) & 1)) return true;
    hit(p_wait_end);
    if (const auto result = resume_wait_animation(c, Process(c).base, WaitAnimationCaller::fighter_mode))
        return *result;
    return unsupported_move_transfer(c, c->r[A0], MoveTransfer::call);
}

// Holding someone: keep him attached.
bool mode_master(gsp_t *c, const W &)
{
    hit(p_master);
    update_held_wrestler(c, c->r[A13]);
    return true;
}

// Bouncing off the ropes: stopped; when the bounce is over, turn round and run back.
bool mode_bouncing(gsp_t *c, const W &w)
{
    hit(p_bounce);
    wr_long(c, c->r[A13] + P::OBJ_XVEL, c->r[A0] = 0);
    wr_long(c, c->r[A13] + P::OBJ_ZVEL, 0);
    if (!(((c->r[A0] = my(c, P::ANIMODE)) >> N::MODE_END_BIT) & 1)) return true;
    hit(p_bounce_end);
    set_fighter_word(c, c->r[A13], FighterWord::move_direction, c->r[A0] = fighter_word(c, c->r[A13], FighterWord::move_direction) ^ (G::MOVE_LEFT + G::MOVE_RIGHT));
    c->r[A1] = (fighter_word(c, c->r[A13], FighterWord::next_facing) & (G::MOVE_UP + G::MOVE_DOWN)) | c->r[A0];
    set_fighter_word(c, c->r[A13], FighterWord::facing, c->r[A1]);
    if (!anim1a(c, w.run2_anim)) return false;
    setmode(c, P::MODE_RUNNING);
    return true;
}

// #punchblock: mode normal again, the push animation and its sounds.
bool punchblock(gsp_t *c, const W &w)
{
    hit(p_punchblock);
    setmode(c, P::MODE_NORMAL);
    return anim1a(c, w.push_anim) && play_move_sound(c, w.wsnd, S::PUSH_T1) && play_move_sound(c, w.wsnd, S::PUSH_T2);
}

// Blocking: held long with him blocking too, close: push him off. A button: the block's own table (push), unless the
// block is let go - then mode_normal has it.
bool mode_block(gsp_t *c, const W &w)
{
    hit(p_block);
    if (w.clear_hits) set_my(c, P::CONSECUTIVE_HITS, c->r[A0] = 0);
    set_my(c, P::BLOCK_TIME, c->r[A0] = my(c, P::BLOCK_TIME) + 1);
    if (s32(c->r[A0]) >= 160) {
        hit(p_block_long);
        c->r[A0] = opponent_mode(c, c->r[A13]);
        if (c->r[A0] == P::MODE_BLOCK && s32(c->r[A0] = fighter_target(c, c->r[A13], TargetField::x)) < 0x61 && s32(c->r[A0]) >= 45) {
            hit(p_block_opp);
            if (s32(c->r[A0] = fighter_target(c, c->r[A13], TargetField::z)) < 30) return punchblock(c, w);  // JRLT: its RETS is ours
        }
    }
    if ((c->r[A0] = my(c, P::BUT_VAL_DOWN) & 0x1F) == 0) return true;
    c->r[A2] = c->r[A0];
    if (!(((c->r[A0] = my(c, P::BUT_VAL_CUR)) >> G::PLAYER_BLOCK_BIT) & 1)) {
        hit(p_block_release);
        setmode(c, P::MODE_NORMAL);
        return run_move(c, w.mode_routes->modes[P::MODE_NORMAL].address);
    }
    hit(p_block_button);
    const auto &actions = *w.block_actions;
    const bool push = (actions.push_inputs & (1u << c->r[A2])) != 0;
    c->r[A0] = push ? actions.push : actions.idle;
    if (!push) return true;
    const Frame f(c);
    return punchblock(c, w);
}

// A puppet (thrown / held by someone): if nobody holds him for a while, stand up.
bool mode_puppet(gsp_t *c, const W &)
{
    hit(p_pp);
    if ((c->r[A0] = grapple_partner(c, c->r[A13])) != 0 &&
        (c->r[A1] = grapple_partner(c, c->r[A0])) == c->r[A13]) {
        hit(p_pp_held);
        return true;
    }
    c->r[A14] = my(c, P::PUPPET_TIME);
    c->r[A0] = rd_word(c, A.pcnt);
    set_my(c, P::PUPPET_TIME, c->r[A0]);
    if ((c->r[A0] -= c->r[A14]) != 1) {
        hit(p_pp_new);
        set_my(c, P::PUPPET_TICKS, c->r[A14] = 1);
        return true;
    }
    set_my(c, P::PUPPET_TICKS, c->r[A0] = my(c, P::PUPPET_TICKS) + 1);
    if (s32(c->r[A0]) < s32(kPuppetTimeout)) return true;
    hit(p_pp_timeout);
    setmode(c, P::MODE_NORMAL);
    c->r[A0] = fighter_word(c, c->r[A13], FighterWord::character) << 6;  // FACE24TBL #stand_tbl
    if (!(((c->r[A14] = fighter_word(c, c->r[A13], FighterWord::facing)) >> G::MOVE_UP_BIT) & 1)) {
        hit(p_pp_face);
        c->r[A0] += 32;
    }
    return anim1a(c, rd_long(c, A.stand_tbl + c->r[A0]));
}

// In the air off a turnbuckle: the stick drifts him in z and x.
bool mode_inair2(gsp_t *c, const W &)
{
    hit(p_ia2);
    const uint32_t stick = c->r[A0] = my(c, P::STICK_VAL_CUR);
    c->r[A1] = (stick >> G::PLAYER_UP_BIT) & 1 ? 0u - kZdrift2 : (stick >> G::PLAYER_DOWN_BIT) & 1 ? kZdrift2 : 0;
    if (c->r[A1]) hit(p_ia2_z);
    wr_long(c, c->r[A13] + P::OBJ_ZPOS, c->r[A14] = rd_long(c, c->r[A13] + P::OBJ_ZPOS) + c->r[A1]);
    c->r[A1] = (stick >> G::PLAYER_LEFT_BIT) & 1 ? 0u - kXdrift : (stick >> G::PLAYER_RIGHT_BIT) & 1 ? kXdrift : 0;
    if (c->r[A1]) hit(p_ia2_x);
    wr_long(c, c->r[A13] + P::OBJ_XPOS, c->r[A14] = rd_long(c, c->r[A13] + P::OBJ_XPOS) + c->r[A1]);
    return true;
}

// Finish the escape on the same tick as the fiftieth press.
bool escape_pin(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<clear_wrestler_combo>(c)) return false;

    uint32_t pinner = 0;
    for (unsigned i = 0; i < G::NUM_WRES; ++i) {
        r[A2] = wrestler_at_slot(c, pin_escape.players + i * 32);
        if (r[A2] && (rd_long(c, r[A2] + P::STATUS_FLAGS) & P::M_DID_PIN)) {
            pinner = r[A2];
            break;
        }
    }
    const auto flags = rd_word(c, pinner + P::STATUS_FLAGS) & ~P::M_DID_PIN;
    wr_word(c, pinner + P::STATUS_FLAGS, flags);
    if (!(flags & P::M_DID_RAISEARM)) {
        r[A8] = pinner;
        const auto slot = fighter_word(c, pinner, FighterWord::character);
        wr_long(c, pinner + P::SPECIAL_MOVE_ADDR, rd_long(c, pin_escape.animation_table + slot * 32));
    }

    set_fighter_word(c, c->r[A13], FighterWord::mode, P::MODE_ONGROUND);
    r[A1] = fighter_word(c, c->r[A13], FighterWord::roster_slot);
    set_result_flags(c, r[A1]);
    if (!call_cpp<adjust_health>(c, {{A0, 2}})) return false;
    for (auto field : {P::GETUP_TIME, P::DELAY_METER, P::I_WILL_DIE}) set_my(c, field, 0);
    set_my(c, P::OBJ_PAL, my(c, P::MY_PAL));
    r[A8] = r[A13];
    r[A10] = 41; // MOVE_NAME_ANNC's escape message
    set_result_flags(c, pin_escape.message);
    if (!create(c, G::MESSAGE_PID, pin_escape.message)) return false;
    const auto status = r[A13] + P::STATUS_FLAGS;
    wr_long(c, status, (rd_long(c, status) | P::M_DID_BUCKOFF | P::M_NEW_BUCKOFF) &
                       ~(P::M_DO_BUCKOFF | P::M_PINNED | P::M_PINABLE));
    if (!anim1a(c, rd_long(c, pin_escape.hit_ground + fighter_word(c, c->r[A13], FighterWord::character) * 32))) return false;
    set_my(c, P::ANIMODE, my(c, P::ANIMODE) | N::MODE_NOCOLLIS);

    for (unsigned i = 0; i < G::NUM_WRES; ++i) {
        r[A2] = wrestler_at_slot(c, pin_escape.players + i * 32);
        if (!r[A2]) continue;
        const auto at = r[A2] + P::STATUS_FLAGS;
        const auto state = rd_long(c, at);
        if (state & P::M_DID_RAISEARM) wr_long(c, at, state & ~P::M_DID_RAISEARM);
    }
    r[A14] = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const auto player = wrestler_at_slot(c, pin_escape.players + i * 32);
        if (player) set_fighter_word(c, player, FighterWord::control_type, 0);
    }
    if (!call_cpp<count_extra_wrestlers>(c)) return false;
    uint32_t announcer;
    { Frame frame(c); announcer = find_other_process(c, G::ANNC_PID, ~0u); }
    if (announcer) {
        r[A14] = process_wake_address(c, announcer);
        if (!gsp_sub(c, r[A14], pin_escape.announcer_wait, 0))
            set_process_ticks(c, announcer, r[A14] = 1);
    }
    return true;
}

// Down for good: once per fall decide whether he may "buck off" (a player who has won a round - or the player of the
// 8-on-1 -, his combo meter lit, inside the ring, no finishing move going on): then count his button presses, 50 and
// he gets up (#dobuck). A zombie (8-on-1) runs off after its animation, replaced after 10 seconds.
bool mode_dead(gsp_t *c, const W &)
{
    hit(p_dd);
    uint32_t *r = c->r;
    auto set_flag = [&](uint32_t m) { set_my(c, P::STATUS_FLAGS, r[A14] = my(c, P::STATUS_FLAGS) | m); };
    r[A14] = my(c, P::STATUS_FLAGS);
    if ((r[A14] >> P::B_ZOMBIE) & 1) {
        hit(p_dd_zombie);
        set_my(c, P::ZOMBIE_TIME, r[A14] = my(c, P::ZOMBIE_TIME) + 1);
        if (s32(r[A14]) >= s32(10 * D::TSEC)) {
            hit(p_dd_zombie_change);
            return call_cpp<replace_wrestler>(c);
        }
        if (!(((r[A14] = my(c, P::ANIMODE)) >> N::MODE_END_BIT) & 1)) return true;
        hit(p_dd_zombie_run);
        set_flag(P::M_CAN_XFORM);
        r[A14] = s32(rd_long(c, A.worldtlx)) >> 16;
        const bool left = s32(r[A14]) >= s32(R::RING_X_CENTER - 200);
        if (left) hit(p_dd_run_left);
        set_my(c, P::STICK_VAL_CUR, r[A14] = left ? G::MOVE_LEFT : G::MOVE_RIGHT);
        if (!anim1a(c, A.start_run_anim)) return false;
        r[A14] = rd_long(c, A.run_speeds + (fighter_word(c, c->r[A13], FighterWord::character) << 5));
        if (left) r[A14] = 0u - r[A14];
        wr_long(c, c->r[A13] + P::OBJ_XVEL, r[A14]);
        return true;
    }
    if (((r[A14] >> P::B_DID_BUCKOFF) & 1) || ((r[A14] >> P::B_NO_BUCKOFF) & 1)) {
        hit(p_dd_decided);
        return true;
    }
    if (!((r[A14] >> P::B_DO_BUCKOFF) & 1)) {
        if ((r[A14] = rd_word(c, A.royal_rumble)) != 0) return true;
        bool buck;
        if (eight_on_one(c)) {  // the 8-on-1: only the player
            hit(p_dd_8on1);
            buck = s32(r[A14] = fighter_word(c, c->r[A13], FighterWord::roster_slot)) < 2;
        } else {  // lost a round already?
            r[A0] = rd_word(c, A.p1rounds);
            if ((r[A14] = fighter_word(c, c->r[A13], FighterWord::team)) == 0) r[A0] = rd_word(c, A.p2rounds);
            buck = r[A0] != 0;
        }
        if (buck) {
            r[A8] = r[A13];
            buck = combo_available(c, r[A13]) && (r[A14] = fighter_word(c, c->r[A13], FighterWord::ring_level)) == 0 &&
                   (r[A14] = rd_word(c, A.in_finish_move)) == 0 && (r[A14] = rd_word(c, A.finish_completed)) == 0;
        }
        if (!buck) {
            hit(p_dd_no);
            set_flag(P::M_NO_BUCKOFF);
            return true;
        }
        hit(p_dd_yes);
        set_my(c, P::BUCKOFF_COUNT, r[A14] = 0);
        set_flag(P::M_DO_BUCKOFF);
    }
    hit(p_dd_count);  // the presses this tick (bits set in BUT_VAL_DOWN)
    r[A0] = my(c, P::BUT_VAL_DOWN);
    r[A1] = 0;
    for (uint32_t v = r[A0]; v; v &= v - 1) r[A1]++;
    r[A14] = 0;
    set_my(c, P::BUCKOFF_COUNT, r[A0] = my(c, P::BUCKOFF_COUNT) + r[A1]);
    if (s32(r[A0]) < s32(kBuckoffPresses)) return true;
    hit(p_dd_buck);
    return escape_pin(c);
}

bool apply_fighter_mode(gsp_t *c, const W &w, FighterModeRoute route)
{
    if (route.action == FighterModeAction::idle) {
        hit(p_rets);
        return true;
    }
    const Frame f(c);
    switch (route.action) {
    case FighterModeAction::attached: return mode_attached(c, w);
    case FighterModeAction::waiting_for_animation: return mode_waitanim(c, w);
    case FighterModeAction::master: return mode_master(c, w);
    case FighterModeAction::block: return mode_block(c, w);
    case FighterModeAction::bouncing: return mode_bouncing(c, w);
    case FighterModeAction::puppet: return mode_puppet(c, w);
    case FighterModeAction::in_air: return mode_inair2(c, w);
    case FighterModeAction::dead: return mode_dead(c, w);
    case FighterModeAction::generated:
        hit(p_called);
        return run_move(c, route.address);
    case FighterModeAction::idle: break;
    }
    return unsupported_move_transfer(c, route.address, MoveTransfer::call);
}

void move_w(gsp_t *c, const W &w)
{
    hit(p_move);
    c->r[A11] = w.secret_moves;
    if (!call_cpp<check_secret_moves>(c)) return;
    const auto mode = fighter_word(c, c->r[A13], FighterWord::mode);
    const auto &routes = *w.mode_routes;
    if (mode >= routes.modes.size()) {
        invalid_fighter_control(c, routes.source_table, mode, MoveTransfer::call);
        return;
    }
    const auto route = routes.modes[mode];
    // The source table lookup does not carry for any valid mode.
    c->c = 0;
    set_result_flags(c, c->r[A0] = route.address);
    apply_fighter_mode(c, w, route);
}

template <int I>
int move_entry(gsp_t *c)
{
    move_w(c, ws[I]);
    return c->stop ? 1 : returns(c);
}
template <int I, Handler F>
int mode_entry(gsp_t *c)
{
    F(c, ws[I]);
    return c->stop ? 1 : returns(c);
}

template <int I>
bool register_w(const Symbols &s, std::string &error)
{
    W &w = ws[I];
    const std::string m = std::string(w.module) + "::", pre = w.prefix;
    w.move = s(w.move_name);
    w.secret_moves = s(w.secret_name);
    w.mode_routes = find_fighter_modes(w.move);
    const uint32_t block = s((m + "mode_block").c_str());
    w.block_actions = find_block_actions(block);
    w.push_anim = s((pre + "_4_push_anim").c_str());
    w.run2_anim = s((pre + "_run2_anim").c_str());
    const uint32_t attached = s((m + "mode_attached").c_str()), waitanim = s((m + "mode_waitanim").c_str()),
                   master = s((m + "mode_master").c_str()), bouncing = s((m + "mode_bouncing").c_str());
    if (!error.empty()) return false;
    if (!w.block_actions) {
        error = m + "mode_block has no generated actions";
        return false;
    }
    if (!w.mode_routes || w.mode_routes->character >= fighters_by_character.size() ||
        fighters_by_character[w.mode_routes->character]) {
        error = m + "has invalid generated fighter controls";
        return false;
    }
    fighters_by_character[w.mode_routes->character] = &w;
    static std::vector<std::string> names;
    names.reserve(64);
    const std::tuple<uint32_t, gsp_native_fn, std::string> regs[] = {
        {w.move, move_entry<I>, std::string(w.move_name) + " (C++)"},
        {attached, mode_entry<I, mode_attached>, m + "mode_attached (C++)"},
        {waitanim, mode_entry<I, mode_waitanim>, m + "mode_waitanim (C++)"},
        {master, mode_entry<I, mode_master>, m + "mode_master (C++)"},
        {block, mode_entry<I, mode_block>, m + "mode_block (C++)"},
        {bouncing, mode_entry<I, mode_bouncing>, m + "mode_bouncing (C++)"}};
    for (const auto &[addr, fn, name] : regs) {
        names.push_back(name);
        if (!register_native(addr, 1, fn, names.back().c_str())) {
            error = "cannot register " + name;
            return false;
        }
    }
    return true;
}

template <int... I>
bool register_all(const Symbols &s, std::string &error, std::integer_sequence<int, I...>)
{
    return (register_w<I>(s, error) && ...);
}

}  // namespace

void bind_pin_escape(const Symbols &s)
{
    bind_combo_message(s);
    bind_health_adjustment(s);
    bind_round_reset(s);
    pin_escape = {s("__blk592#buckoff_tbl"), s("hitonground_tbl"), s("process_ptrs"), s("MOVE_NAME_ANNC"), s("arw_bwait")};
}

bool finish_pin_escape_count(gsp_t *c)
{
    const auto counter = c->r[A13] + P::BUCKOFF_COUNT;
    const auto count = c->r[A0] = gsp_add(c, rd_word(c, counter), c->r[A1], 0);
    wr_word(c, counter, count);
    gsp_sub(c, count, kBuckoffPresses, 0);
    return static_cast<int32_t>(count) < static_cast<int32_t>(kBuckoffPresses) || escape_pin(c);
}

bool execute_fighter_move(gsp_t *c, uint32_t character)
{
    if (character >= fighters_by_character.size() || !fighters_by_character[character])
        return invalid_fighter_control(c, A.roster_dispatch, character, MoveTransfer::tail);
    const auto &w = *fighters_by_character[character];
    c->c = 0;
    set_result_flags(c, c->r[A0] = w.move);
    move_w(c, w);
    return !c->stop;
}

bool register_moves(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_match_roster(s);
    bind_sound_effects(s);
    bind_turnbuckle(s);
    bind_climb_exits(s);
    bind_ladder_match(s);
    bind_life_data(s);
    bind_secret_moves(s);
    bind_pin_escape(s);
    A = {s("PCNT"), s("__blk634#stand_tbl"),
         s("royal_rumble"), s("p1rounds"), s("p2rounds"), s("in_finish_move"),
         s("finish_completed"), s("WORLDTLX"), s("start_run_anim"), s("__blk592#run_speeds"),
         s("DOINK::mode_puppet"), s("DOINK::mode_inair2"), s("DOINK::mode_dead"), s("__blk488#code_addr")};
    if (!error.empty()) return false;
    fighters_by_character.fill(nullptr);
    for (const auto &[addr, fn, name] :
         {std::tuple{A.puppet, &mode_entry<2, mode_puppet>, "mode_puppet (C++)"},
          std::tuple{A.inair2, &mode_entry<2, mode_inair2>, "mode_inair2 (C++)"},
          std::tuple{A.dead, &mode_entry<2, mode_dead>, "mode_dead (C++)"}})
        if (!register_native(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return register_all(s, error, std::make_integer_sequence<int, sizeof(ws) / sizeof(ws[0])>{});
}

}  // namespace wwf::game

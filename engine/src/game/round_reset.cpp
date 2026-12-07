// WRESTLE.ASM: between-round positioning, timers and process tables.
#include "game/fighter_motion.h"
#include "game/lifebar.h"
#include "game/round_reset.h"
#include "game/mproc.h"
#include "game/process_pool.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
namespace R = eq::ring;
// The overload set is ambiguous as a template argument; registration keeps the 1-arg form.
bool restore_human_control_cpp(gsp_t *c) { return restore_human_control(c); }
struct {
    uint32_t players, pieces, object_lists, starts[2], animations, hyper, tick, active;
    uint32_t round, time, hits, announced, reduce, opponents, left, top;
} data;

template<bool (*F)(gsp_t *)> int entry(gsp_t *c) { return F(c) ? returns(c) : 1; }

// *_ani_init: the same code for all eight (TAKER.ASM's clears ATTIMG_CUR_FRAME first).
struct Stance {
    uint32_t entry, stand2, torso2, stand4, torso4;
    bool clear_attached_frame = false;
};
Stance stances[8];
struct { uint32_t taunt, scripts, halt, die; } intro;

bool start_stance(gsp_t *c, const Stance &stance)
{
    auto &r = c->r;
    if (stance.clear_attached_frame) {
        r[A0] = 0;
        c->z = 1;
        wr_long(c, r[A13] + P::ATTIMG_CUR_FRAME, 0);
    }
    const bool right = (fighter_word(c, r[A13], FighterWord::facing) & (1u << G::PLAYER_RIGHT_BIT)) != 0;
    if (!call_cpp<change_anim1a>(c, {{A0, right ? stance.stand2 : stance.stand4}}) ||
        !call_cpp<change_anim2a>(c, {{A0, right ? stance.torso2 : stance.torso4}})) return false;
    if (!right) {
        save_register(c, r[A10]);
        r[A10] = r[A13];
        set_result_flags(c, intro.taunt);
        if (!create(c, G::TAUNT_PID, intro.taunt)) return false;
        r[A10] = restore_register(c);
    }
    return true;
}

int stance_entry(gsp_t *c)
{
    for (const auto &stance : stances)
        if (stance.entry == program_counter(c)) return start_stance(c, stance) ? returns(c) : 1;
    return 0;
}

uint32_t taunt_control(gsp_t *c, uint32_t owner)
{
    static_assert(P::PLYR_TYPE == GSP_PROCESS_TAUNT_WORD_BITS);
    if (c->fs[0] == 16 && owner - c->process_ram_base < GSP_PROCESS_NORMAL_BITS) {
        if (const auto *slot = presentation_task(c, owner)) {
            const auto input = slot->round_taunt_word.get();
            return c->fe[0] ? gsp_sext(input, 16) : gsp_zext(input, 16);
        }
    }
    return fighter_word(c, owner, FighterWord::control_type);
}

int round_taunt(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, intro.halt);
    set_result_flags(c, r[A0]);
    if (!r[A0]) return die(c, intro.die);
    save_register(c, r[A10]);
    { Frame frame(c); read_switches(c); }
    r[A10] = restore_register(c);
    r[A0] = taunt_control(c, r[A13]);
    set_result_flags(c, r[A0]);
    if (r[A0]) {
        if (!roll_chance(c, 250)) return die(c, intro.die);
    } else {
        for (const auto [field, bit] : {std::pair{P::STICK_VAL_CUR, G::MOVE_UP_BIT},
                                        std::pair{P::BUT_VAL_CUR, G::PLAYER_BLOCK_BIT}}) {
            r[A0] = rd_word(c, r[A10] + field);
            set_result_flags(c, r[A0]);
            const bool held = (r[A0] & (1u << bit)) != 0;
            c->z = !held;
            if (!held) return die(c, intro.die);
        }
    }
    save_register(c, r[A13]);
    r[A13] = r[A10];
    const auto slot = fighter_word(c, r[A13], FighterWord::character);
    r[A0] = rd_long(c, gsp_add(c, slot << 5, intro.scripts, 0));
    set_result_flags(c, r[A0]);
    if (!call_cpp<change_anim1a>(c)) return 1;
    r[A13] = restore_register(c);
    return die(c, intro.die);
}

bool clear_processes(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = 0;
    constexpr auto piece_count = G::NUM_WRES * G::MAX_PIECES;
    r[A1] = data.pieces;
    set_result_flags(c, piece_count);
    for (r[A2] = piece_count; r[A2]; --r[A2], r[A1] += 32) wr_long(c, r[A1], 0);
    r[A1] = data.players;
    set_result_flags(c, G::NUM_WRES);
    for (r[A2] = G::NUM_WRES; r[A2]; --r[A2], r[A1] += 32) set_wrestler_at_slot(c, r[A1], 0);
    return true;
}

template<bool created>
bool set_player_pointer(gsp_t *c)
{
    auto &r = c->r;
    const auto slot = r[created ? A10 : A1], p = r[created ? A0 : A13];
    set_wrestler_at_slot(c, gsp_add(c, slot << 5, data.players, 0), p);
    set_result_flags(c,slot);
    if (created) {
        set_fighter_word(c, p, FighterWord::team, r[A9]);
        set_fighter_word(c, p, FighterWord::roster_slot, slot);
        set_fighter_word(c, p, FighterWord::character, r[A11]);
    }
    return true;
}

} // namespace

bool count_extra_wrestlers(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = data.players;
    r[A2] = 0;
    for (r[A1] = G::NUM_WRES; r[A1]; --r[A1]) {
        r[A14] = rd_long(c,r[A0]);
        r[A0] += 32;
        if (r[A14]) ++r[A2];
    }
    r[A2] = gsp_sub(c,r[A2],2,0);
    wr_word(c,data.reduce,r[A2]);
    return true;
}

bool position_match_camera(gsp_t *c)
{
    wr_long(c,data.left,(R::RING_X_CENTER-200) << 16);
    c->r[A14] = rd_word(c,data.opponents);
    c->r[A0] = 0xffe50000u;
    if (!gsp_sub(c,c->r[A14],2,0)) {
        c->r[A0] = 0xffe90000u;
        set_result_flags(c,c->r[A0]);
    }
    wr_long(c,data.top,c->r[A0]);
    return true;
}

namespace {
bool reset_special_watchdogs(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = data.active;
    r[A1] = 1;
    while ((r[A0] = next_process_slot(c, r[A0])) != 0) {
        r[A14] = read_process_id(c, r[A0]);
        if (gsp_sub(c,r[A14],G::SMOVE_PID,0)) continue;
        set_process_wake_address(c, r[A0], rd_long(c,r[A0]+P::SM_RESET_ADDRESS));
        set_process_ticks(c, r[A0], 1);
    }
    set_result_flags(c,0);
    return true;
}

template<bool second>
bool reset_wrestler(gsp_t *c)
{
    auto &r = c->r;
    { const Frame f(c); get_process_ptr(c); }
    const auto p = r[A13] = r[A0];
    set_result_flags(c,p);
    if (!p) return true;
    if (!call_cpp<restore_human_control_cpp>(c)) return false;
    set_fighter_word(c, p, FighterWord::dizzy_count, 0);
    r[A10] = fighter_word(c, p, FighterWord::roster_slot);
    if (!second) {
        wr_word(c,p+P::DELAY_METER,14*60);
        return place_starting_wrestler(c);
    }
    wr_word(c,p+P::IMMOBILIZE_TIME,30);
    for (auto f : {P::GETUP_TIME,P::AUTO_PIN_CNTDOWN,P::CONSECUTIVE_HITS}) wr_word(c,p+f,0);
    for (auto f : {P::SPECIAL_MOVE_ADDR,P::LAST_HIT_TIME,P::LAST_FLING_ATTEMPT,P::HIT_GATE_TIME,
                   P::LAST_HEADHOLD,P::LAST_SPUNCH,P::LAST_SKICK,P::LAST_FLING,P::LAST_HIPTOSS,P::LAST_DAMAGE})
        wr_long(c,p+f,0);
    wr_long(c,p+P::STATUS_FLAGS,rd_long(c,p+P::STATUS_FLAGS) & P::SF_RESET_MASK);
    set_process_ticks(c, p, r[A14] = 1);
    return refresh_round_wrestler(c);
}

template<bool second>
bool reset_round(gsp_t *c)
{
    auto &r = c->r;
    save_register(c,r[A13]);
    if (second) wr_word(c,data.announced,r[A14] = 0);
    for (r[A1] = 0; r[A1] < G::NUM_WRES; ) {
        save_register(c,r[A1]);
        if (!call_cpp<reset_wrestler<second>>(c)) return false;
        r[A1] = restore_register(c)+1;
        gsp_sub(c,r[A1],G::NUM_WRES,0);
    }
    r[A13] = restore_register(c);
    if (second) return true;
    r[A0] = gsp_add(c,rd_word(c,data.round),1,0);
    wr_word(c,data.round,r[A0]);
    if (!call_cpp<init_round_life>(c) || !call_cpp<reset_special_watchdogs>(c)) return false;
    wr_word(c,data.time,9);
    wr_word(c,data.time+16,9);
    wr_word(c,data.time+32,0);
    wr_word(c,data.hits,0);
    return call_cpp<count_extra_wrestlers>(c);
}
}

bool clear_match_processes(gsp_t *c) { return clear_processes(c); }
bool publish_created_player(gsp_t *c) { return set_player_pointer<true>(c); }

bool set_current_player_pointer(gsp_t *c) { return set_player_pointer<false>(c); }

bool init_wrestler_animation(gsp_t *c)
{
    const auto p = c->r[A13];
    set_fighter_animation_speed(c, p, 256);
    wr_word(c,p+P::I_WILL_DIE,0);
    c->r[A14] = rd_word(c,data.hyper);
    wr_word(c,p+P::WALK_FAST,c->r[A14]);
    wr_long(c,p+P::ATTIMG_CUR_FRAME,0);
    const auto slot = fighter_word(c, p, FighterWord::character);
    c->r[A0] = rd_long(c,gsp_add(c,slot*32,data.animations,0));
    set_result_flags(c,c->r[A0]);
    for (const auto &stance : stances) {
        if (stance.entry == c->r[A0]) {
            const Frame frame(c);
            return start_stance(c, stance);
        }
    }
    return call(c, c->r[A0]); // Preserve the indirect call for other table entries.
}

bool place_starting_wrestler(gsp_t *c)
{
    auto &r = c->r;
    const auto p = r[A13], side = fighter_word(c, p, FighterWord::team);
    unsigned teammates = 0;
    for (auto link = data.players; ; link += 32) {
        const auto other = wrestler_at_slot(c, link);
        if (other == p) break;
        if (other && fighter_word(c, other, FighterWord::team) == side) ++teammates;
    }
    const auto row = data.starts[side != 0]+teammates*64;
    wr_long(c,p+P::OBJ_XPOS,rd_word(c,row) << 16);
    wr_long(c,p+P::OBJ_ZPOS,rd_word(c,row+16) << 16);
    set_fighter_word(c, p, FighterWord::ground_height, R::MAT_Y);
    r[A2] = fighter_word(c, p, FighterWord::ground_height) << 16;
    r[A1] = rd_long(c,p+P::OBJ_YVEL);
    const auto height = r[A1]-r[A2];
    wr_long(c,p+P::OBJ_YPOS,r[A2]+(static_cast<int32_t>(height)<0 ? 0 : height));
    const auto objects = rd_long(c,data.object_lists+r[A10]*32);
    wr_long(c,p+P::OBJ_BASE,objects);
    r[A10] = gsp_add(c,objects,G::MAX_PIECES*32,0);
    r[A9] = row+48;
    const auto facing = rd_word(c,row+32);
    set_fighter_word(c, p, FighterWord::next_facing, facing);
    set_fighter_word(c, p, FighterWord::facing, facing);
    for (auto f : {P::PLYRMODE,P::PLYR_DIZZY,P::ANIMODE,P::ANIMODE2,P::INRING}) wr_word(c,p+f,0);
    for (auto f : {P::OBJ_XVEL,P::OBJ_YVEL,P::OBJ_ZVEL}) wr_long(c,p+f,0);
    if (!call_cpp<init_wrestler_animation>(c)) return false;
    r[A14] = rd_word(c,data.tick);
    wr_word(c,p+P::FOOT_PCNT,r[A14]);
    set_result_flags(c,r[A14]);
    return true;
}

bool reset_next_round(gsp_t *c)
{
    return call_cpp<reset_round<false>>(c) && call_cpp<reset_round<true>>(c);
}

void bind_round_reset(const Symbols &s)
{
    bind_process_ptrs(s);
    bind_process_lists(s);
    bind_random(s);
    bind_round_life(s);
    intro = {s("do_taunt"), s("__blk345#taunt_t"), s("HALT"), s("SUCIDE")};
    stances[0] = {s("bret_ani_init"), s("hrt_stand2_anim"), s("hrt_torso2_anim"), s("hrt_stand4_anim"), s("hrt_torso4_anim")};
    stances[1] = {s("razor_ani_init"), s("rzr_stand2_anim"), s("rzr_torso2_anim"), s("rzr_stand4_anim"), s("rzr_torso4_anim")};
    stances[2] = {s("taker_ani_init"), s("und_stand2_anim"), s("und_torso2_anim"), s("und_stand4_anim"), s("und_torso4_anim"), true};
    stances[3] = {s("yoko_ani_init"), s("yok_stand2_anim"), s("yok_torso2_anim"), s("yok_stand4_anim"), s("yok_torso4_anim")};
    stances[4] = {s("shawn_ani_init"), s("shn_stand2_anim"), s("shn_torso2_anim"), s("shn_stand4_anim"), s("shn_torso4_anim")};
    stances[5] = {s("bam_ani_init"), s("bam_stand2_anim"), s("bam_torso2_anim"), s("bam_stand4_anim"), s("bam_torso4_anim")};
    stances[6] = {s("doink_ani_init"), s("dnk_stand2_anim"), s("dnk_torso2_anim"), s("dnk_stand4_anim"), s("dnk_torso4_anim")};
    stances[7] = {s("lex_ani_init"), s("lex_stand2_anim"), s("lex_torso2_anim"), s("lex_stand4_anim"), s("lex_torso4_anim")};
    data = {s("process_ptrs"),s("wres0_objs"),s("obj_look"),{s("__blk432#team1_starts"),s("__blk432#team2_starts")},
            s("__blk443#init_addr"),s("hyper_speed_on"),s("PCNT"),s("ACTIVE"),s("current_round"),
            s("match_time"),s("any_hits"),s("annc_rnd_winner_done"),s("reduce_bog"),s("NUM_OPPS"),s("WORLDTLX"),s("WORLDTLY")};
}

bool register_round_reset(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_round_reset(s);
    const std::pair<uint32_t,gsp_native_fn> routines[] = {
        {intro.taunt,round_taunt}, {s("CLEAR_PROCESSES"),entry<clear_processes>}, {s("set_process_ptr"),entry<set_player_pointer<false>>},
        {s("set_process_ptr2"),entry<set_player_pointer<true>>}, {s("init_reduce_bog"),entry<count_extra_wrestlers>},
        {s("init_scroller"),entry<position_match_camera>}, {s("reset_smoves"),entry<reset_special_watchdogs>},
        {s("ani_init"),entry<init_wrestler_animation>}, {s("reset_start"),entry<place_starting_wrestler>},
        {s("reset_wrestle"),entry<reset_wrestler<false>>}, {s("reset_wrestle2"),entry<reset_wrestler<true>>},
        {s("reset_for_round"),entry<reset_round<false>>}, {s("reset_for_round2"),entry<reset_round<true>>},
        {s("reset_start2"),entry<refresh_round_wrestler>}
    };
    if (!error.empty()) return false;
    for (const auto &stance : stances)
        if (!register_native_entry(stance.entry,stance_entry,"fighter starting stance")) { error="cannot register fighter stance"; return false; }
    for (auto [pc,fn] : routines)
        if (!register_native_entry(pc,fn,"WRESTLE: round setup")) { error="cannot register round setup"; return false; }
    return true;
}
}

// Small routines of the wrestler code (WRESTLE.ASM, WRESTLE2.ASM), rewritten in C++: the closest opponent and the
// process table, the controls (switch words -> a player's buttons and stick; every wrestler's controls once a tick),
// the ring's vertical lines (rope, mat edge: x at a z), where a wrestler stands (ring or floor), his facing (flip,
// behind, moving away).
//
// Each is registered at its entry for the original's callers and callable from C++; the registers and flags they
// leave are the original's (callers test the carry of is_a14_behind and ck_ignore, the Z of the switch readers).
#include "game/fighter_motion.h"
#include "game/drone_state.h"
#include <string>
#include <tuple>

#include "game/held_controls.h"
#include "game/ropes.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/state_access.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace D = eq::display;
namespace R = eq::ring;
namespace N = eq::anim;

struct Addr {
    uint32_t switches_down, switches_up,
        mv_tbl, vln_right_rope, vln_left_rope, vln_right_matedge, vln_left_matedge, xflip_table, gamstate, start_offs;
} A;
uint32_t process_table;
struct { uint32_t punch, block, power_punch, kick, power_kick, up; } durations;
struct { uint32_t but_offs, but_offs2, joy_offs, switches_cur, status; } inputs;

using native::Probe;
using native::hit;
Probe held_count("update_joy_dtime: held input"), released_count("update_joy_dtime: released input");
Probe skipped_dead("ck_live_teammates: dead partner"), found("teammates: same side"), alone("teammates: none");
Probe p_line_in("leaves (C++): calc_line_x: in range"), p_line_out("leaves (C++): calc_line_x: out of range"),
    p_rope_left("leaves (C++): get_rope_x: left rope"), p_ground_outside("leaves (C++): calc_ground_y: outside"),
    p_ground_mat("leaves (C++): calc_ground_y: climbing through: on the mat"),
    p_xf_left("leaves (C++): set_wrestler_xflip: facing left"), p_behind("leaves (C++): is_a14_behind: behind"),
    p_ck_ignore("leaves (C++): ck_ignore: moving away"), p_wres_drone("leaves (C++): wres_get_*: a drone"),
    p_sw_immobile("leaves (C++): read_switches: immobilized"), p_sw_drone("leaves (C++): read_switches: a drone"),
    p_sw_human("leaves (C++): read_switches: a human"), p_sw_left("leaves (C++): read_switches: facing left"),
    p_att("leaves (C++): keep_attached: attached"), p_att_left("leaves (C++): keep_attached: holder faces left"),
    p_master("leaves (C++): master_keep_attached: attached"),
    p_master_lift("leaves (C++): master_keep_attached: lifted to the held one's floor");

// MOVE *a,Rd (a load): N, Z from the value, V clear.
uint32_t load(gsp_t *c, uint32_t addr, int field = 0)
{
    const uint32_t v = load_field(c, addr, field);
    GSP_NZ(c, v);
    c->v = 0;
    return v;
}

// The 5 button bits of player a0 in one switch word (a1 kept: PUSH / PULL; Z from the OR).
void but_val(gsp_t *c, uint32_t switches)
{
    uint32_t *r = c->r;
    const uint32_t keep = r[A1];
    r[A1] = load(c, gsp_add(c, load(c, gsp_add(c, gsp_sll(c, r[A0], 4), inputs.but_offs2, 0)), switches, 0)) & 0x18;
    r[A0] = load(c, gsp_add(c, load(c, gsp_add(c, gsp_sll(c, r[A0], 4), inputs.but_offs, 0)), switches, 0)) & 0x07;
    c->z = (r[A0] |= r[A1]) == 0;
    r[A1] = keep;
}

// The switch offset table selects a word for each player. AND keeps its sign flag and sets Z from the masked bits.
void switch_bits(gsp_t *c, uint32_t switches, uint32_t offsets, uint32_t mask)
{
    const uint32_t index = c->r[A0] << 4;
    const uint32_t offset = rd_word(c, offsets + index);
    const uint32_t address = gsp_add(c, switches, offset, 0);
    c->r[A0] = load(c, address) & mask;
    c->z = c->r[A0] == 0;
}

void stick_val(gsp_t *c, uint32_t switches) { switch_bits(c, switches, inputs.joy_offs, 0x0f); }
void start_cur(gsp_t *c) { switch_bits(c, inputs.switches_cur, A.start_offs, 1); }

// a0 = a wrestler: a human's switches (player a0's), a drone's own field.
void wres_val(gsp_t *c, void (*human)(gsp_t *), DroneWord drone_field)
{
    uint32_t *r = c->r;
    if ((r[A14] = observe_fighter_word(c, r[A0], FighterWord::control_type)) != 0) {
        hit(p_wres_drone);
        r[A0] = drone_state(c, r[A0]).word(drone_field);
        set_result_flags(c, r[A0]);
        return;
    }
    r[A0] = observe_fighter_word(c, r[A0], FighterWord::roster_slot);
    const Frame f(c);  // callr
    human(c);
}

}  // namespace

uint32_t wrestler_process_at(gsp_t *c, uint32_t index)
{
    const auto table = c->roster_ram_base ? c->roster_ram_base : process_table;
    return wrestler_at_slot(c, table + index * 32);
}

uint32_t wrestler_at_slot(gsp_t *c, uint32_t address)
{
    if (c->roster_ram_base)
        if (const auto *slot = roster_slot(c, address)) return *slot;
    return rd_long(c, address);
}

uint32_t load_wrestler_at_slot(gsp_t *c, uint32_t address)
{
    return c->fs[1] == 32 ? wrestler_at_slot(c, address) : load_field(c, address, 1);
}

uint32_t observe_wrestler_at_slot(gsp_t *c, uint32_t address)
{
    const auto wrestler = load_wrestler_at_slot(c, address);
    set_result_flags(c, wrestler);
    return wrestler;
}

void set_wrestler_at_slot(gsp_t *c, uint32_t address, uint32_t wrestler)
{
    if (c->roster_ram_base) {
        if (auto *slot = roster_slot(c, address)) {
            *slot = wrestler;
            return;
        }
    }
    wr_long(c, address, wrestler);
}

// These two queries preserve the comparison flags expected by the move handlers.
uint32_t opponent_process(gsp_t *c, uint32_t fighter)
{
    const auto index = fighter_target(c, fighter, TargetField::slot);
    set_result_flags(c, index);
    return read_process_ptr(c, index);
}

uint32_t opponent_mode(gsp_t *c, uint32_t fighter)
{
    return load(c, opponent_process(c, fighter) + P::PLYRMODE);
}

void get_opp_process(gsp_t *c) { c->r[A0] = opponent_process(c, c->r[A13]); }
void get_opp_plyrmode(gsp_t *c) { c->r[A0] = opponent_mode(c, c->r[A13]); }

void bind_process_ptrs(const Symbols &s) { process_table = s("process_ptrs"); }

// WRESTLE2.ASM searches all seven slots, including the last one after any holes.
bool has_teammate(gsp_t *c, uint32_t wrestler, Teammates which)
{
    c->r[A0] = wrestler;
    c->r[A1] = fighter_word(c, wrestler, FighterWord::team);
    for (unsigned i = 0; i < G::NUM_WRES; ++i) {
        const auto candidate = observe_wrestler_at_slot(c, process_table + i * c->fs[1]);
        if (!candidate) continue;
        gsp_sub(c, wrestler, candidate, 0);
        if (wrestler == candidate) continue;
        c->r[A14] = fighter_word(c, candidate, FighterWord::team);
        gsp_sub(c, c->r[A1], c->r[A14], 0);
        if (c->r[A1] != c->r[A14]) continue;
        if (which == Teammates::living) {
            c->r[A14] = fighter_word(c, candidate, FighterWord::mode);
            gsp_sub(c, c->r[A14], P::MODE_DEAD, 0);
            if (c->r[A14] == P::MODE_DEAD) {
                hit(skipped_dead);
                continue;
            }
        }
        hit(found);
        c->c = 1;
        return true;
    }
    hit(alone);
    c->c = 0;
    return false;
}

bool choose_leap(gsp_t *c)
{
    auto &r = c->r;
    const auto wrestler = r[A13];
    const auto mode = fighter_track(c, wrestler, FighterTrack::main).read(TrackWord::mode) & ~N::MODE_STATUS;
    fighter_track(c, wrestler, FighterTrack::main).write(TrackWord::mode, r[A1] = mode);
    r[A14] = rd_long(c, wrestler + P::OBJ_XVEL);
    r[A0] = rd_long(c, wrestler + P::OBJ_ZVEL) | r[A14];
    if (r[A0]) {
        r[A1] = fighter_word(c, wrestler, FighterWord::move_direction);
        const auto facing = fighter_word(c, wrestler, FighterWord::next_facing);
        r[A0] = rd_long(c, gsp_add(c, facing * 32, A.mv_tbl, 0));
        set_result_flags(c, r[A0]);
        const bool allowed = ((r[A1] >> (r[A0] & 31)) & 1) != 0;
        c->z = !allowed;
        if (!allowed) return true;
    }
    set_result_flags(c, mode);
    r[A0] = mode | N::MODE_STATUS;
    c->z = 0;
    fighter_track(c, wrestler, FighterTrack::main).write(TrackWord::mode, r[A0]);
    return true;
}

bool pin_nearest(gsp_t *c)
{
    const auto p = c->r[A13];
    const auto slot = gsp_add(c, fighter_target(c, p, TargetField::slot) * 32, process_table, 0);
    const auto victim = c->r[A0] = wrestler_at_slot(c, slot);
    wr_long(c, p + P::WHOIHIT, victim);
    wr_long(c, victim + P::WHOPINNEDME, p);
    const auto flags = rd_word(c, victim + P::STATUS_FLAGS);
    set_result_flags(c, flags);
    c->r[A14] = flags | P::M_PINNED;
    c->z = 0;
    wr_word(c, victim + P::STATUS_FLAGS, c->r[A14]);
    return true;
}

// a1 = a wrestler's number -> a0 = his process (a1 kept).
uint32_t read_process_ptr(gsp_t *c, uint32_t player)
{
    return observe_wrestler_at_slot(c, gsp_add(c, gsp_sll(c, player, 5), process_table, 0));
}

void get_process_ptr(gsp_t *c) { c->r[A0] = read_process_ptr(c, c->r[A1]); }

void bind_input_durations(const Symbols &s)
{
    durations = {s("punch_dtime1"), s("block_dtime1"), s("powerp_dtime1"), s("kick_dtime1"),
                 s("powerk_dtime1"), s("up_dtime1")};
}

namespace {
void read_duration(gsp_t *c, uint32_t table)
{
    const auto address = gsp_add(c, table, c->r[A0] * 16, 0);
    c->r[A0] = load(c, address);
}

void update_durations(gsp_t *c, uint32_t bits, uint32_t address, unsigned count)
{
    auto &r = c->r;
    for (unsigned i = 0; i < count; ++i, bits >>= 1) {
        hit(bits & 1 ? held_count : released_count);
        r[A1] = bits & 1 ? rd_word(c, address) + 1 : 0;
        store_field(c, address, 0, r[A1]);
        address = gsp_add(c, address, 16 * G::NUM_WRES, 0);
    }
    r[A0] = bits;
    r[A2] = address;
    r[A3] = 0;
}
} // namespace

void get_punch_dtime(gsp_t *c) { read_duration(c, durations.punch); }
void get_powerp_dtime(gsp_t *c) { read_duration(c, durations.power_punch); }
void get_powerk_dtime(gsp_t *c) { read_duration(c, durations.power_kick); }
void bind_input_direction(const Symbols &s) { A.mv_tbl = s("mv_tbl"); }

// Duration tables have one word per wrestler for each button or direction.
void update_joy_dtime(gsp_t *c)
{
    const auto w = c->r[A13];
    const auto button_index = fighter_word(c, w, FighterWord::roster_slot) * 16;
    update_durations(c, rd_word(c, w + P::BUT_VAL_CUR), durations.punch + button_index, 5);
    const auto stick_index = fighter_word(c, w, FighterWord::roster_slot) * 16;
    update_durations(c, rd_word(c, w + P::STICK_VAL_CUR), durations.up + stick_index, 4);
}

void get_start_cur(gsp_t *c) { start_cur(c); }
void get_start_down(gsp_t *c) { switch_bits(c, A.switches_down, A.start_offs, 1); }
void get_but_val_cur(gsp_t *c) { but_val(c, inputs.switches_cur); }
uint32_t current_player_buttons(gsp_t *c, uint32_t player)
{
    const auto offset = player * 16;
    const auto first = inputs.switches_cur + rd_word(c, inputs.but_offs + offset);
    const auto second = inputs.switches_cur + rd_word(c, inputs.but_offs2 + offset);
    return (rd_word(c, first) & 0x07) | (rd_word(c, second) & 0x18);
}
void get_but_val_down(gsp_t *c) { but_val(c, A.switches_down); }
void get_stick_val_cur(gsp_t *c) { stick_val(c, inputs.switches_cur); }
namespace {
native::Probe combined("held controls: both players"), active_buttons("held controls: active buttons"),
              active_sticks("held controls: active sticks");

uint32_t read_held(gsp_t *c, HeldControls mode, bool pressed = false)
{
    const bool both = mode == HeldControls::both_buttons;
    if (!pressed) native::hit(both ? combined : (mode == HeldControls::active_buttons ? active_buttons : active_sticks));
    const auto players = both ? 3u : (c->r[A2] = rd_word(c, inputs.status));
    c->r[A1] = 0;
    for (unsigned player = 0; player < 2; ++player) {
        if (!(players & (1u << player))) continue;
        c->r[A0] = player;
        Frame frame(c);
        if (mode == HeldControls::active_sticks) get_stick_val_cur(c);
        else if (pressed) get_but_val_down(c);
        else get_but_val_cur(c);
        c->r[A1] |= c->r[A0];
    }
    c->r[A0] = c->r[A1];
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    return c->r[A0];
}
} // namespace

uint32_t poll_held_controls(gsp_t *c, HeldControls mode)
{
    Frame frame(c);
    return read_held(c, mode);
}

uint32_t read_pressed_buttons(gsp_t *c)
{
    return read_held(c, HeldControls::active_buttons, true);
}

void bind_held_controls(const Symbols &s)
{
    A.switches_down = s("switches_down");
    A.switches_up = s("switches_up");
    inputs = {s("but_offs"), s("but_offs2"), s("joy_offs"), s("switches_cur"), s("PSTATUS")};
}

void get_stick_val_down(gsp_t *c) { stick_val(c, A.switches_down); }
void get_stick_val_up(gsp_t *c) { stick_val(c, A.switches_up); }
void wres_get_but_val_down(gsp_t *c) { wres_val(c, get_but_val_down, DroneWord::pressed_buttons); }
void wres_get_stick_val_down(gsp_t *c) { wres_val(c, get_stick_val_down, DroneWord::pressed_stick); }
void wres_get_stick_val_up(gsp_t *c) { wres_val(c, get_stick_val_up, DroneWord::released_stick); }

// The line contains inclusive Z endpoints and one X word per Z coordinate.
RingLineSample sample_ring_line(gsp_t *c, uint32_t table, uint32_t z)
{
    const auto bottom = rd_word(c, table + 0x30);
    if (static_cast<int32_t>(z) > static_cast<int32_t>(bottom)) return {0, z, bottom, false};
    const auto top = rd_word(c, table + 0x10);
    const auto distance = z - top;
    if (static_cast<int32_t>(z) < static_cast<int32_t>(top)) return {0, distance, top, false};
    const auto row = table + 16 * distance;
    return {rd_word(c, row + 0x40), row, 0, true};
}

uint32_t calc_line_x_for(gsp_t *c, uint32_t line, uint32_t wrestler)
{
    const auto z = load(c, wrestler + P::OBJ_ZPOSINT);
    const auto sample = sample_ring_line(c, line, z);
    if (sample.in_range) {
        hit(p_line_in);
        gsp_add(c, sample.cursor - line, line, 0);
        GSP_NZ(c, sample.x);  // the reference's last step loads the X word: N and Z from it, V clear
        c->v = 0;
    } else {
        hit(p_line_out);
        gsp_sub(c, z, sample.limit, 0);
        c->z = 1;
    }
    c->r[A1] = sample.cursor;
    c->r[A0] = sample.x;
    return sample.x;
}

void calc_line_x(gsp_t *c) { calc_line_x_for(c, c->r[A6], c->r[A13]); }

// a13 -> a0 = x of the nearer side rope at his z (a6 kept).
void get_rope_x(gsp_t *c)
{
    uint32_t *r = c->r;
    const uint32_t keep = r[A6];
    const Frame push(c);  // PUSH a6
    r[A6] = A.vln_right_rope;
    const auto x = load(c, r[A13] + P::OBJ_XPOSINT);
    gsp_sub(c, r[A0] = x, R::RING_X_CENTER, 0);
    if (!(static_cast<int32_t>(x) > static_cast<int32_t>(R::RING_X_CENTER))) {
        hit(p_rope_left);
        r[A6] = A.vln_left_rope;
    }
    {
        const Frame f(c);
        calc_line_x(c);
    }
    r[A6] = keep;
    GSP_NZ(c, keep);  // the reference's last step pops a6: N and Z from it, V clear, the carry from the call
    c->v = 0;
}

// Outside the mat edges the wrestler stands on the floor. Climbing back
// through the ropes places the wrestler on the mat again.
template <bool Legacy>
void update_ground(gsp_t *c, uint32_t fighter)
{
    const auto publish = [c](Reg reg, uint32_t value) {
        if constexpr (Legacy) c->r[reg] = value;
        return value;
    };
    const auto store = [c, fighter](uint32_t field, uint32_t value) {
        if constexpr (Legacy) store_field(c, fighter + field, 0, value);
        else wr_word(c, fighter + field, value);
    };
    const auto outside = publish(A0, observe_fighter_word(c, fighter, FighterWord::ring_level));
    const auto z = load(c, fighter + P::OBJ_ZPOSINT);
    const uint32_t priority = outside ? (static_cast<int32_t>(z) > 0x5BD ? 117 : 103) : 112;
    if constexpr (Legacy) {
        if (outside) gsp_sub(c, publish(A0, z), 0x5BD, 0);
    }
    store(P::OBJ_PRIORITY, publish(A1, priority));
    const auto x = load(c, fighter + P::OBJ_XPOSINT);
    const auto edge_x = [&](uint32_t line) {
        if constexpr (Legacy) {
            const auto edge = calc_line_x_for(c, publish(A6, line), fighter);
            gsp_sub(c, publish(A1, x), edge, 0);
            return edge;
        } else {
            return sample_ring_line(c, line, z).x;
        }
    };
    const auto right = edge_x(A.vln_right_matedge);
    if (static_cast<int32_t>(x) >= static_cast<int32_t>(right) ||
        static_cast<int32_t>(x) <= static_cast<int32_t>(edge_x(A.vln_left_matedge))) {
        hit(p_ground_outside);
        store(P::GROUND_Y, 0);
        const auto game = publish(A0, load(c, A.gamstate));
        if constexpr (Legacy) gsp_sub(c, game, G::INPREGAME2, 0);
        if (game != G::INPREGAME2) store(P::INRING, publish(A0, 1));
        return;
    }
    if (publish(A14, load(c, fighter + P::CLIMBING_THRU))) {
        hit(p_ground_mat);
        store(P::GROUND_Y, publish(A0, R::MAT_Y));
        if constexpr (Legacy) {
            GSP_NZ(c, R::MAT_Y);  // the reference's movi MAT_Y sets N and Z from it, V clear
            c->v = 0;
            c->z = 1;
        }
        store(P::INRING, publish(A0, 0));
    }
}

void calc_ground_y(gsp_t *c) { update_ground<true>(c, Process(c).base); }
void update_wrestler_ground(gsp_t *c, uint32_t fighter) { update_ground<false>(c, fighter); }

// a0 = a wrestler: his image flipped unless he faces right.
bool set_wrestler_xflip_answer(gsp_t *c, bool &answer)
{
    set_wrestler_xflip(c);
    answer = c->c != 0;  // boundary: the leaf's carry
    return true;
}

void set_wrestler_xflip(gsp_t *c)
{
    uint32_t *r = c->r;
    const bool right = ((r[A14] = observe_fighter_word(c, r[A0], FighterWord::facing)) >> G::PLAYER_RIGHT_BIT) & 1;
    r[A14] = load(c, r[A0] + P::OBJ_CONTROL);
    if (!right) {
        hit(p_xf_left);
        r[A14] |= D::M_FLIPH;
    } else {
        r[A14] &= ~D::M_FLIPH;
    }
    c->z = r[A14] == 0;
    store_field(c, r[A0] + P::OBJ_CONTROL, 0, r[A14]);
}

// a14 = a wrestler: C set when a13 has him behind (faces away from him). a1 kept.
void is_a14_behind(gsp_t *c)
{
    uint32_t *r = c->r;
    const uint32_t a1 = load(c, r[A14] + P::OBJ_XPOSINT);
    const auto difference = gsp_sub(c, load(c, r[A13] + P::OBJ_XPOSINT), a1, 0);
    r[A14] = difference;
    const int bit = (difference >> 31) ? G::MOVE_RIGHT_BIT : G::MOVE_LEFT_BIT;  // he is on my right / my left
    r[A14] = observe_fighter_word(c, r[A13], FighterWord::facing);
    const bool behind = !((r[A14] >> bit) & 1);
    GSP_NZ(c, r[A1]);  // the reference's last step restores a1: N and Z from it, V clear
    c->v = 0;
    c->c = behind;
    if (behind) hit(p_behind);
}

// C set (ignore the button) if he moves away from the way he faces (mv_tbl: the MOVE_DIR bit per NEW_FACING_DIR).
bool moving_away_from_opponent(gsp_t *c, uint32_t fighter)
{
    uint32_t *r = c->r;
    r[A1] = observe_fighter_word(c, fighter, FighterWord::move_direction);
    r[A0] = load(c, gsp_add(c, gsp_sll(c, observe_fighter_word(c, fighter, FighterWord::next_facing), 5), A.mv_tbl, 0), 1);
    const bool away = ((r[A1] >> (r[A0] & 31)) & 1) != 0;
    c->z = !away;
    c->c = away;
    if (away) hit(p_ck_ignore);
    return away;
}

// The caller tests the carry: true means "ignore the button".
bool ck_ignore(gsp_t *c) { return moving_away_from_opponent(c, c->r[A13]); }

// Once a tick, every wrestler's controls into his process: a human's from the switches, a drone's from its own
// DRN_* fields (its "joystick"), none while immobilized. STICK_REL_* are the stick relative to his facing (mirrored
// through xflip_table when he faces left).
void read_switches(gsp_t *c)
{
    uint32_t *r = c->r;
    auto field = [&](uint32_t f) { return r[A10] + f; };
    auto rel = [&](uint32_t stick) {  // a0 = the stick relative to his facing
        r[A0] = stick;
        const bool faces_left = !(((r[A14] = load(c, field(P::FACING_DIR))) >> G::PLAYER_RIGHT_BIT) & 1);
        c->z = faces_left;
        if (faces_left) {
            hit(p_sw_left);
            r[A0] = load(c, gsp_add(c, gsp_sll(c, r[A0], 4), A.xflip_table, 0));
        }
    };
    r[A9] = process_table;
    for (r[A11] = G::NUM_WRES; r[A11] != 0; r[A11]--) {
        r[A10] = observe_wrestler_at_slot(c, r[A9]);
        r[A9] += 32;
        if (!r[A10]) continue;
        r[A14] = load(c, field(P::IMMOBILIZE_TIME));
        if (static_cast<int32_t>(r[A14]) > 0) {
            hit(p_sw_immobile);
            r[A14] = 0;
            c->z = 1;
            for (uint32_t f : {P::BUT_VAL_CUR, P::BUT_VAL_DOWN, P::BUT_VAL_UP, P::STICK_VAL_CUR, P::STICK_VAL_DOWN,
                               P::STICK_VAL_UP, P::STICK_REL_CUR, P::STICK_REL_NEW})
                store_field(c, field(f), 0, 0);
            continue;
        }
        if ((r[A14] = load(c, field(P::PLYR_TYPE))) != 0) {
            hit(p_sw_drone);
            const auto controls = drone_state(c, r[A10]);
            const std::pair<DroneWord, uint32_t> fields[] = {
                {DroneWord::buttons, P::BUT_VAL_CUR}, {DroneWord::pressed_buttons, P::BUT_VAL_DOWN},
                {DroneWord::released_buttons, P::BUT_VAL_UP}, {DroneWord::stick, P::STICK_VAL_CUR},
                {DroneWord::pressed_stick, P::STICK_VAL_DOWN}, {DroneWord::released_stick, P::STICK_VAL_UP},
            };
            for (const auto &[from, to] : fields) store_field(c, field(to), 0, controls.word(from));  // flags kept
        } else {
            hit(p_sw_human);
            r[A8] = load(c, field(P::PLYRNUM));
            r[A1] = gsp_sll(c, r[A8], 4);
            r[A5] = load(c, gsp_add(c, r[A1], inputs.joy_offs, 0));
            r[A6] = load(c, gsp_add(c, r[A1], inputs.but_offs, 0));
            r[A7] = load(c, gsp_add(c, r[A1], inputs.but_offs2, 0));
            for (const auto &[sw, f] : {std::pair{inputs.switches_cur, P::BUT_VAL_CUR},
                                        std::pair{A.switches_down, P::BUT_VAL_DOWN},
                                        std::pair{A.switches_up, P::BUT_VAL_UP}}) {
                r[A1] = load(c, gsp_add(c, r[A7], sw, 0)) & 0x18;
                r[A0] = load(c, gsp_add(c, r[A6], sw, 0)) & 0x07;
                c->z = (r[A0] |= r[A1]) == 0;
                store_field(c, field(f), 0, r[A0]);
            }
            for (const auto &[sw, f] : {std::pair{inputs.switches_cur, P::STICK_VAL_CUR},
                                        std::pair{A.switches_down, P::STICK_VAL_DOWN},
                                        std::pair{A.switches_up, P::STICK_VAL_UP}}) {
                r[A0] = load(c, gsp_add(c, r[A5], sw, 0)) & 0x0F;
                c->z = r[A0] == 0;
                store_field(c, field(f), 0, r[A0]);
            }
        }
        rel(load(c, field(P::STICK_VAL_CUR)));
        store_field(c, field(P::STICK_REL_CUR), 0, r[A0]);
        r[A0] = load(c, field(P::STICK_VAL_UP));
        r[A1] = load(c, field(P::STICK_VAL_DOWN));
        const bool changed = (r[A0] |= r[A1]) != 0;
        c->z = !changed;
        if (changed) rel(load(c, field(P::STICK_VAL_CUR)));  // the stick changed
        store_field(c, field(P::STICK_REL_NEW), 0, r[A0]);
    }
}

namespace {

// The attached one (b) put where the holder (h) holds him: h's position plus h's ATTACH_*OFF (x mirrored unless h
// faces right). Leaves a0 = 1 with the flags of the last add (the callers test Z).
uint32_t observed_grapple_partner(gsp_t *c, uint32_t fighter)
{
    const auto partner = load_grapple_partner(c, fighter);
    set_result_flags(c, partner);
    return partner;
}

uint32_t observed_grapple_offset(gsp_t *c, uint32_t fighter, GrappleOffset axis)
{
    const auto offset = fighter_grapple_offset(c, fighter, axis);
    set_result_flags(c, offset);
    return offset;
}

// Returns the answer the callers test: Z clear after the final X add (a held one at zero X is released).
bool hold_at(gsp_t *c, uint32_t h, uint32_t b)
{
    uint32_t *r = c->r;
    store_field(c, b + P::OBJ_YVEL, 1, r[A0] = 0);
    c->z = 1;
    auto follow = [&](uint32_t pos, GrappleOffset axis) {
        r[A0] = load(c, h + pos, 1);
        r[A1] = gsp_sll(c, observed_grapple_offset(c, h, axis), 16);
        return gsp_add(c, r[A0], r[A1], 0);
    };
    store_field(c, b + P::OBJ_ZPOS, 1, r[A0] = follow(P::OBJ_ZPOS, GrappleOffset::z));
    store_field(c, b + P::OBJ_YPOS, 1, r[A0] = follow(P::OBJ_YPOS, GrappleOffset::y));
    r[A0] = load(c, h + P::OBJ_XPOS, 1);
    r[A1] = gsp_sll(c, observed_grapple_offset(c, h, GrappleOffset::x), 16);
    const bool faces_left = !(((r[A2] = observe_fighter_word(c, h, FighterWord::facing)) >> G::MOVE_RIGHT_BIT) & 1);
    c->z = faces_left;
    if (faces_left) {
        hit(p_att_left);
        r[A1] = gsp_sub(c, 0, r[A1], 0);
    }
    const auto x = gsp_add(c, r[A0], r[A1], 0);
    store_field(c, b + P::OBJ_XPOS, 1, r[A0] = x);
    r[A0] = 1;  // movk
    return x != 0;
}

}  // namespace

// a13 = the held one: put him where his holder (ATTACH_PROC) holds him. Returns the answer the flow's branch
// reads: true while the flags after the routine say attached (Z clear after the final X add).
bool follow_holder(gsp_t *c, uint32_t held)
{
    uint32_t *r = c->r;
    if ((r[A2] = observed_grapple_partner(c, held)) == 0 || (r[A0] = observed_grapple_partner(c, r[A2])) == 0)
        return false;
    hit(p_att);
    return hold_at(c, r[A2], held);
}

// a13 = the holder: put the one attached to him (a10 = ATTACH_PROC) where he holds him; one on the ground (not a
// ghost) lifts the holder to stay at or above his y less the offset.
void update_held_wrestler(gsp_t *c, uint32_t holder)
{
    uint32_t *r = c->r;
    if ((r[A10] = observed_grapple_partner(c, holder)) == 0 || (r[A0] = observed_grapple_partner(c, r[A10])) == 0)
        return;
    hit(p_master);
    r[A0] = load(c, r[A10] + P::OBJ_YPOS, 1);
    r[A14] = gsp_sll(c, observe_fighter_word(c, r[A10], FighterWord::ground_height), 16);
    const bool above_floor = static_cast<int32_t>(r[A0]) > static_cast<int32_t>(r[A14]);
    gsp_sub(c, r[A0], r[A14], 0);
    if (!above_floor && !(((r[A14] = load(c, r[A10] + P::ANIMODE)) >> N::MODE_GHOST_BIT) & 1)) {
        r[A0] = load(c, r[A10] + P::OBJ_YPOS, 1);
        r[A14] = gsp_sll(c, observed_grapple_offset(c, holder, GrappleOffset::y), 16);
        r[A0] = gsp_sub(c, r[A0], r[A14], 0);
        const auto held_top = r[A0];
        r[A14] = load(c, holder + P::OBJ_YPOS, 1);
        const bool higher = static_cast<int32_t>(held_top) > static_cast<int32_t>(r[A14]);
        gsp_sub(c, r[A0], r[A14], 0);
        if (higher) {
            hit(p_master_lift);
            store_field(c, holder + P::OBJ_YPOS, 1, r[A0]);
        }
    }
    hold_at(c, holder, r[A10]);
}

// The callers test Z (jrnz still attached): true when the flags after the routine say attached.
bool keep_attached(gsp_t *c)
{
    return follow_holder(c, c->r[A13]);
}
void master_keep_attached(gsp_t *c) { update_held_wrestler(c, c->r[A13]); }

namespace {

template <void (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

void bind_ground_height(const Symbols &s)
{
    A.vln_right_matedge = s("vln_right_matedge");
    A.vln_left_matedge = s("vln_left_matedge");
    A.gamstate = s("GAMSTATE");
}

void bind_rope_edges(const Symbols &s)
{
    A.vln_right_rope = s("vln_right_rope");
    A.vln_left_rope = s("vln_left_rope");
}

bool register_wrestle_leaves(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_input_durations(s);
    bind_held_controls(s);
    bind_process_ptrs(s);
    A = {s("switches_down"), s("switches_up"), s("mv_tbl"), 0, 0,
         s("vln_right_matedge"), s("vln_left_matedge"), s("__blk335#xflip_table"), s("GAMSTATE"), s("start_offs")};
    bind_rope_edges(s);
    if (!error.empty()) return false;
    const std::tuple<const char *, gsp_native_fn> regs[] = {
        {"get_all_buttons_cur2", [](gsp_t *c){ read_held(c, HeldControls::both_buttons); return returns(c); }},
        {"get_all_buttons_cur", [](gsp_t *c){ read_held(c, HeldControls::active_buttons); return returns(c); }},
        {"get_all_sticks_cur", [](gsp_t *c){ read_held(c, HeldControls::active_sticks); return returns(c); }},
        {"ck_any_teammates", [](gsp_t *c) { has_teammate(c, c->r[A0], Teammates::any); return returns(c); }},
        {"ck_live_teammates", [](gsp_t *c) { has_teammate(c, c->r[A0], Teammates::living); return returns(c); }},
        {"get_opp_plyrmode", entry<get_opp_plyrmode>},
        {"get_opp_process", entry<get_opp_process>},
        {"get_process_ptr", entry<get_process_ptr>},
        {"update_joy_dtime", entry<update_joy_dtime>},
        {"get_block_dtime", [](gsp_t *c) { read_duration(c, durations.block); return returns(c); }},
        {"get_powerp_dtime", entry<get_powerp_dtime>},
        {"get_kick_dtime", [](gsp_t *c) { read_duration(c, durations.kick); return returns(c); }},
        {"get_powerk_dtime", entry<get_powerk_dtime>},
        {"get_punch_dtime", entry<get_punch_dtime>},
        {"get_start_cur", entry<get_start_cur>},
        {"get_start_down", entry<get_start_down>},
        {"get_but_val_cur", entry<get_but_val_cur>},
        {"get_but_val_down", entry<get_but_val_down>},
        {"get_all_buttons_down", [](gsp_t *c) { read_pressed_buttons(c); return c->stop ? 1 : returns(c); }},
        {"get_stick_val_cur", entry<get_stick_val_cur>},
        {"get_stick_val_down", entry<get_stick_val_down>},
        {"get_stick_val_up", entry<get_stick_val_up>},
        {"wres_get_but_val_down", entry<wres_get_but_val_down>},
        {"wres_get_stick_val_down", entry<wres_get_stick_val_down>},
        {"wres_get_stick_val_up", entry<wres_get_stick_val_up>},
        {"calc_line_x", entry<calc_line_x>},
        {"get_rope_x", entry<get_rope_x>},
        {"calc_ground_y", entry<calc_ground_y>},
        {"set_wrestler_xflip", entry<set_wrestler_xflip>},
        {"is_a14_behind", entry<is_a14_behind>},
        {"ck_ignore", entry<ck_ignore>},
        {"read_switches", entry<read_switches>},
        {"keep_attached", entry<keep_attached>},
        {"master_keep_attached", entry<master_keep_attached>},
    };
    for (const auto &[name, fn] : regs) {
        const uint32_t addr = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name + " (C++)";
            return false;
        }
    }
    return true;
}

}  // namespace wwf::game

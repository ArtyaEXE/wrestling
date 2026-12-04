// The wrestlers' sequence modules (*SEQ*.ASM): the ANI_CODE handlers their scripts call that are not made of the
// move steps (xmoves) - sounds for another wrestler, the smoke and sparks of Doink, and the like.
#include "game/integer_math.h"
#include "game/palette.h"
#include "game/sequence_handlers.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

#include <string>
#include <utility>

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sound_h;

struct {
    uint32_t master, defaults;
    uint32_t prcslp, sucide, no_debris, reduce_bog, frqdeldie, delobjdie, shocking;
    uint32_t body_smoke, smokepuff, hand_sparks, one_spark, smoke_lists, x_tbl, y_tbl, smoke_image, spark_image,
        spark_list;
    uint32_t smoke_made, spark_made, body_wake, puff_wake, hands_wake, spark_wake;
    uint32_t blue, announce, move_name, ropes[2], opp_xvel[2], spirit_pull,
        spirit_push, salt;
} a;

// ---- sounds ----

native::Probe p_attached("impact_sound: the one held yells"), p_none("impact_sound: nobody held");

// WRSNDXI who,snd: the wrestler `who`'s own sound for move `snd`, else the default one (none if 0). PUSH a0,a1 (two
// registers: field 1, PULL sets the flags).
bool wrsndx(gsp_t *c, int who, uint32_t snd)
{
    auto &r = c->r;
    save_register(c, r[A0]);
    save_register(c, r[A1]);
    r[A1] = rd_word(c, r[who] + P::WRESTLERNUM);
    r[A14] = S::LAST_MOVE + 1;
    r[A1] = gsp_add(c, gsp_add(c, gsp_sll(c, r[A1] * r[A14], 4), snd * 16, 0), a.master, 0);
    set_result_flags(c, r[A0] = rd_word(c, r[A1]));
    bool ok = true;
    if (!c->z) {
        if (c->n) {
            r[A1] = a.defaults + snd * 16;
            set_result_flags(c, r[A0] = rd_word(c, r[A1]));
        }
        if (!c->z) ok = call_cpp<play_table_sound>(c);
    }
    r[A1] = restore_register(c);
    r[A0] = restore_register(c);
    return ok;
}

// impact_sound (HRTSEQ4, RZRSEQ3; YOKSEQ3's with his head butt first): the one he holds yells and lands.
template <bool HeadButt>
bool impact_sound(gsp_t *c)
{
    auto &r = c->r;
    if constexpr (HeadButt)
        if (!wrsndx(c, A13, S::HDBUTT_L1) || !wrsndx(c, A13, S::HDBUTT_L2)) return false;
    set_result_flags(c, r[A0] = rd_long(c, r[A13] + P::ATTACH_PROC));
    if (c->z) {
        native::hit(p_none);
        return true;
    }
    native::hit(p_attached);
    return wrsndx(c, A0, S::RUGSLAM_YELL) && wrsndx(c, A0, S::RUGSLAM_IMPACT);
}

// SHNSEQ2::DO_GRUNT: the grab and fling grunts of Shawn.
bool grunt(gsp_t *c) { return wrsndx(c, A13, S::GRABFLING_T1) && wrsndx(c, A13, S::GRABFLING_T2); }

// ---- DNKSEQ3: the smoke and sparks of Doink ----

native::Probe p_effects_off("Doink effects: no debris / reduce_bog"), p_smoke("start_smoke"), p_sparks("start_sparks"),
    p_puff("smokepuff"), p_spark("one_spark"), p_spark_end("one_spark: last frame");

constexpr uint32_t kGrav = 0x4000;  // DNKSEQ3 GRAV
constexpr uint32_t kEffect = eq::sys::DMAWNZ | D::M_3D | D::M_NOCOLL;

int sleep_ticks(gsp_t *c, uint32_t ticks, uint32_t wake) { return sleep(c, a.prcslp, ticks, wake); }  // SLEEPK

// start_smoke (ANI_CODE): no_debris, then reduce_bog; else the smoke trail process for him.
bool start_smoke(gsp_t *c)
{
    auto &r = c->r;
    set_result_flags(c, r[A14] = rd_word(c, a.no_debris));
    if (!c->z || (set_result_flags(c, r[A14] = rd_word(c, a.reduce_bog)), !c->z)) {
        native::hit(p_effects_off);
        return true;
    }
    native::hit(p_smoke);
    r[A10] = r[A13];
    return create(c, 0, a.body_smoke);
}

// start_sparks (ANI_CODE): no_debris | reduce_bog, else the hand buzzer's sparks; MAYBE_SHOCKING anyway.
bool start_sparks(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, a.no_debris);
    r[A1] = rd_word(c, a.reduce_bog);
    r[A14] |= r[A1];
    set_result_flags(c, r[A14]);
    if (!c->z) native::hit(p_effects_off);
    else {
        native::hit(p_sparks);
        r[A10] = r[A13];
        if (!create(c, 0, a.hand_sparks)) return false;
    }
    return create(c, 0, a.shocking);
}

// body_smoke (process; a10 him): 17 puffs, a tick apart.
int body_smoke(gsp_t *c)
{
    c->r[A11] = 0;
    c->z = 1;
    if (!create(c, 0, a.smokepuff)) return 1;
    return sleep_ticks(c, 1, a.body_wake);
}
int body_smoke_wake(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = gsp_add(c, r[A11], 1, 0);
    gsp_sub(c, r[A11], 17, 0);
    if (!(c->n ^ c->v)) return die(c, a.sucide);
    if (!create(c, 0, a.smokepuff)) return 1;
    return sleep_ticks(c, 1, a.body_wake);
}

// The effect's z in a3: his, -2 to 1 at random, in front (+16, 1000h).
bool effect_z(gsp_t *c)
{
    auto &r = c->r;
    r[A3] = rd_word(c, r[A10] + P::OBJ_ZPOSINT);
    draw_zero_to(c, 3);
    r[A0] = gsp_sub(c, r[A0], 2, 0);
    r[A3] = gsp_add(c, gsp_add(c, r[A3], r[A0], 0), 16, 0);
    r[A3] |= 0x1000;
    c->z = r[A3] == 0;
    return true;
}

bool flipped(gsp_t *c)  // his image flipped (BTST B_FLIPH)
{
    c->r[A14] = rd_word(c, c->r[A10] + P::OBJ_CONTROL);
    c->z = !((c->r[A14] >> D::B_FLIPH) & 1);
    return !c->z;
}

// MPYU of his z by Y_SCALE_MULTIPLIER (in `scale`): a1.
void scaled_z(gsp_t *c, int scale)
{
    auto &r = c->r;
    r[scale] = eq::ring::Y_SCALE_MULTIPLIER;
    r[A1] = rd_word(c, r[A10] + P::OBJ_ZPOSINT) * gsp_zext(r[scale], c->fs[1]);
    set_result_flags(c, r[A1]);
}

bool effect_object(gsp_t *c, uint32_t back)  // CALLA BEGINOBJ (it logs its caller)
{
    gsp_push(c, back);
    const bool ok = begin_object(c);
    gsp_pop(c);
    return ok;
}

// smokepuff (process; a10 him, a11 the puff's number): a smoke cloud at point a11 of his body, drifting up; FRQDELDIE.
int smokepuff(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_puff);
    if (!effect_z(c)) return 1;
    draw_zero_to(c, 3);
    r[A0] = gsp_add(c, gsp_sll(c, r[A0], 5), a.smoke_lists, 0);
    r[A9] = rd_long(c, r[A0]);
    r[A6] = 0x00018000u;  // [1,8000h]
    r[A7] = 0xFFFE0000u;  // [-2,0]
    r[A14] = gsp_add(c, gsp_sll(c, r[A11], 4), a.x_tbl, 0);
    r[A1] = rd_word(c, r[A14]);
    r[A0] = rd_word(c, r[A10] + P::OBJ_XPOSINT);
    if (flipped(c)) {
        r[A6] = gsp_sub(c, 0, r[A6], 0);
        r[A1] = gsp_sub(c, 0, r[A1], 0);
    }
    r[A0] = gsp_sll(c, gsp_add(c, r[A0], r[A1], 0), 16);
    r[A14] = gsp_add(c, gsp_sll(c, r[A11], 4), a.y_tbl, 0);
    r[A14] = rd_word(c, r[A14]);
    scaled_z(c, A2);
    r[A2] = gsp_sub(c, rd_word(c, r[A10] + P::OBJ_YPOSINT), r[A14], 0);
    r[A2] = gsp_sll(c, gsp_add(c, r[A2], 0, 0), 16);
    r[A1] = gsp_sub(c, r[A1], r[A2], 0);
    r[A2] = a.smoke_image;
    r[A4] = kEffect;
    r[A5] = G::CLSDEAD;
    if (!effect_object(c, a.smoke_made)) return 1;
    return sleep_ticks(c, 3, a.puff_wake);
}

// hand_sparks (process; a10 him): two sparks every 3 ticks, 11 times.
int hand_sparks(gsp_t *c)
{
    c->r[A11] = 11;
    return create(c, 0, a.one_spark) && create(c, 0, a.one_spark) ? sleep_ticks(c, 3, a.hands_wake) : 1;
}
int hand_sparks_wake(gsp_t *c)
{
    if (!--c->r[A11]) return die(c, a.sucide);
    return create(c, 0, a.one_spark) && create(c, 0, a.one_spark) ? sleep_ticks(c, 3, a.hands_wake) : 1;
}

// one_spark: its next frame of spark_l (a frame every 3 * 3 ticks, gravity each 3); the last: stopped, DELOBJDIE.
int spark_frame(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = r[A11];
    set_result_flags(c, r[A0] = rd_long(c, r[A9]));
    if (c->z) {
        native::hit(p_spark_end);
        r[A0] = 0;
        for (const auto v : {D::OXVEL, D::OYVEL, D::OZVEL}) wr_long(c, r[A8] + v, 0);
        c->pc = a.delobjdie;  // JAUC DELOBJDIE
        return 1;
    }
    r[A9] += 32;
    r[A1] = rd_word(c, r[A8] + D::OCTRL);
    if (!call_cpp<quick_animate_object>(c)) return 1;
    return sleep_ticks(c, 3, a.spark_wake);
}
int spark_wake(gsp_t *c)
{
    auto &r = c->r;
    r[A2] = gsp_add(c, rd_long(c, r[A8] + D::OYVEL), kGrav * 2, 0);
    wr_long(c, r[A8] + D::OYVEL, r[A2]);
    if (--r[A10]) return sleep_ticks(c, 3, a.spark_wake);
    return spark_frame(c);
}

// one_spark (process; a10 him): a spark from his hand buzzer flying off at random.
int one_spark(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_spark);
    draw_zero_to(c, 0xA);
    r[A6] = r[A0] = gsp_sll(c, gsp_sub(c, r[A0], 5, 0), 14);
    draw_zero_to(c, 3);
    r[A7] = r[A0] = gsp_sub(c, 0, gsp_sll(c, gsp_add(c, r[A0], 1, 0), 16), 0);
    if (!effect_z(c)) return 1;
    r[A1] = 0x40;
    r[A0] = rd_word(c, r[A10] + P::OBJ_XPOSINT);
    if (flipped(c)) r[A1] = gsp_sub(c, 0, r[A1], 0);
    r[A0] = gsp_sll(c, gsp_add(c, r[A0], r[A1], 0), 16);
    scaled_z(c, A14);
    r[A14] = gsp_sll(c, gsp_add(c, rd_word(c, r[A10] + P::OBJ_YPOSINT), 0x52, 0), 16);
    r[A1] = gsp_sub(c, r[A1], r[A14], 0);
    r[A2] = a.spark_image;
    r[A4] = kEffect;
    r[A5] = G::CLSDEAD;
    if (!effect_object(c, a.spark_made)) return 1;
    draw_zero_to(c, 0xF);
    r[A0] = gsp_sll(c, gsp_sub(c, r[A0], 7, 0), 14);
    wr_long(c, r[A8] + D::OZVEL, r[A0]);
    r[A9] = a.spark_list;
    r[A11] = 3;
    return spark_frame(c);
}

// SET_OPTIMAL_POSITION (ANI_CODE): the one he hit 70 pixels in front of him.
bool optimal_position(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_long(c, r[A13] + P::WHOIHIT);
    r[A2] = rd_long(c, r[A13] + P::OBJ_XPOS);
    r[A1] = 70u << 16;
    r[A3] = rd_word(c, r[A13] + P::FACING_DIR);
    if ((r[A3] >> G::MOVE_LEFT_BIT) & 1) r[A1] = gsp_sub(c, 0, r[A1], 0);
    r[A2] = gsp_add(c, r[A2], r[A1], 0);
    wr_long(c, r[A0] + P::OBJ_XPOS, r[A2]);
    return true;
}

// set_skeleton_pal / set_my_pal (ANI_CODE): the electrocuted skeleton palette (TEMP_PAL set) and back.
template <bool Skeleton>
bool palette(gsp_t *c)
{
    auto &r = c->r;
    set_result_flags(c, r[A0] = rd_word(c, r[A13] + (Skeleton ? P::SKELETON_PAL : P::MY_PAL)));
    wr_word(c, r[A13] + P::OBJ_PAL, r[A0]);
    r[A14] = rd_word(c, r[A13] + P::STATUS_FLAGS);
    r[A14] = Skeleton ? r[A14] | P::M_TEMP_PAL : r[A14] & ~P::M_TEMP_PAL;
    c->z = r[A14] == 0;
    wr_word(c, r[A13] + P::STATUS_FLAGS, r[A14]);
    return true;
}

// ---- the rest ----

native::Probe p_new_position("BAMSEQ2 #usea0: reappears"), p_burn("BAMSEQ2 #set_pal: burnt blue"),
    p_win("win_announce"), p_ddt("draw_ddt_name"), p_zvel("HRTSEQ3 #set_zvel"), p_tbukl_right("tgt_tbukl: right"),
    p_tbukl_left("tgt_tbukl: left"), p_merge("merge_xvels"), p_spirit("UNDSEQ4 #fireball"), p_salt("YOKSEQ3 #do_salt");

// BAMSEQ2 #usea0 (the end of #set_new_position; a0 the entry): he reappears there.
bool new_position(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_new_position);
    wr_word(c, r[A13] + P::OBJ_XPOSINT, rd_word(c, r[A0]));
    wr_word(c, r[A13] + P::OBJ_ZPOSINT, rd_word(c, r[A0] + 16));
    wr_word(c, r[A13] + P::OBJ_YPOSINT, rd_word(c, r[A0] + 32));
    wr_word(c, r[A13] + P::GROUND_Y, rd_word(c, r[A0] + 32));
    wr_word(c, r[A13] + P::INRING, rd_word(c, r[A0] + 48));
    return true;
}

// BAMSEQ2 #hit_ground: down on the ground at once; #set_pal / #restore_pal: burnt blue (TEMP_PAL) and back.
bool snap_to_ground(gsp_t *c)
{
    wr_word(c, c->r[A13] + P::OBJ_YPOSINT, rd_word(c, c->r[A13] + P::GROUND_Y));
    return true;
}
template <bool Burn>
bool burn_palette(gsp_t *c)
{
    auto &r = c->r;
    if (Burn) {
        native::hit(p_burn);
        if (!call_cpp<get_foreground_palette>(c, {{A0, a.blue}})) return false;
        wr_word(c, r[A13] + P::MY_PAL, rd_word(c, r[A13] + P::OBJ_PAL));
        wr_word(c, r[A13] + P::OBJ_PAL, r[A0]);
    } else
        wr_word(c, r[A13] + P::OBJ_PAL, rd_word(c, r[A13] + P::MY_PAL));
    r[A14] = rd_word(c, r[A13] + P::STATUS_FLAGS);
    r[A14] = Burn ? r[A14] | P::M_TEMP_PAL : r[A14] & ~P::M_TEMP_PAL;
    c->z = r[A14] == 0;
    wr_word(c, r[A13] + P::STATUS_FLAGS, r[A14]);
    return true;
}

// DNKSEQ2 win_announce: announce_rnd_winner now (its a10 him); KILL_PIN_HIM.
bool win_announce(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_win);
    save_register(c, r[A10]);
    r[A10] = r[A13];
    if (!create(c, G::ANNC_PID, a.announce) || !call_cpp<cancel_pin_prompt>(c)) return false;
    r[A10] = restore_register(c);
    return true;
}

// HRTSEQ3 draw_ddt_name: the move name 16 (DDT) for him.
bool ddt_name(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_ddt);
    if (!create(c, G::MESSAGE_PID, a.move_name)) return false;
    wr_long(c, r[A0] + eq::mproc::PA8, r[A13]);
    r[A14] = 16;
    wr_long(c, r[A0] + eq::mproc::PA10, r[A14]);
    return true;
}

// HRTSEQ3 #set_zvel: the z velocity to reach the opponent in the time the x distance takes at 7 pixels a tick.
bool zvel_to_opponent(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_zvel);
    const auto opponent = r[A0] = opponent_process(c, r[A13]);
    r[A14] = rd_word(c, opponent + P::OBJ_XPOSINT);
    const auto t = gsp_sub(c, rd_word(c, r[A13] + P::OBJ_XPOSINT), r[A14], 0);
    c->n = t >> 31;  // ABS: N from the source, Z and V from the result
    r[A1] = c->n ? 0u - t : t;
    c->z = r[A1] == 0;
    c->v = t == 0x80000000u;
    r[A14] = 0x10000 / 7;
    r[A1] = gsp_srl(c, r[A1] * gsp_zext(r[A14], c->fs[1]), 16);
    r[A14] = rd_word(c, r[A13] + P::OBJ_ZPOSINT);
    r[A3] = gsp_sub(c, rd_word(c, opponent + P::OBJ_ZPOSINT), r[A14], 0);
    r[A3] = signed_quotient(c, r[A3], r[A1]);
    r[A3] = gsp_sll(c, r[A3], 16);
    wr_long(c, r[A13] + P::OBJ_ZVEL, r[A3]);
    return true;
}

// SHNSEQ2 tgt_tbukl: the corner post to climb (by which half of the ring he is in) as his target.
bool target_turnbuckle(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = a.ropes[0];
    r[A14] = rd_word(c, r[A13] + P::OBJ_XPOSINT);
    gsp_sub(c, r[A14], eq::ring::RING_X_CENTER, 0);
    if ((c->n ^ c->v) || c->z) {
        native::hit(p_tbukl_left);
        r[A0] = a.ropes[1];
    } else
        native::hit(p_tbukl_right);
    r[A1] = rd_word(c, r[A0]);
    r[A2] = rd_word(c, r[A0] + 16);
    r[A0] += 32;
    r[A2] = gsp_sub(c, r[A2], 16, 0);
    r[A3] = eq::ring::MAT_Y + 80;
    wr_word(c, r[A13] + P::TGT_XOFF, r[A1]);
    wr_word(c, r[A13] + P::TGT_ZOFF, r[A2]);
    wr_word(c, r[A13] + P::TGT_YOFF, r[A3]);
    return true;
}

// SHNSEQ3 / YOKSEQ3 #merge_xvels: his x velocity mixed with the opponent's saved one, quartered.
template <unsigned Module>
bool merge_xvels(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_merge);
    r[A0] = rd_long(c, a.opp_xvel[Module]);
    r[A1] = rd_long(c, r[A13] + P::OBJ_XVEL);
    r[A0] = gsp_sra(c, gsp_add(c, r[A0], r[A1], 0), 2);
    wr_long(c, r[A13] + P::OBJ_XVEL, r[A0]);
    return true;
}

// UNDSEQ4 #fireball (the spirits pull or push), YOKSEQ3 #do_salt: the special object's process for him.
template <int Which>
bool special_process(gsp_t *c)
{
    native::hit(Which == 2 ? p_salt : p_spirit);
    set_result_flags(c, c->r[A11] = c->r[A13]);
    return create(c, 0, Which == 0 ? a.spirit_pull : Which == 1 ? a.spirit_push : a.salt);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
struct ScriptHandler {
    const char *name;
    SequenceCallback invoke;
    gsp_native_fn legacy_entry;
    mutable uint32_t address;
};

template <bool (*Routine)(gsp_t *)>
bool run_script_handler(gsp_t *c)
{
    return Routine(c) && !c->stop;
}

template <bool (*Routine)(gsp_t *)>
constexpr ScriptHandler script_handler(const char *name)
{
    return {name, [](gsp_t *c) { return call_cpp<run_script_handler<Routine>>(c); },
            static_cast<gsp_native_fn>(entry<Routine>), 0};
}

const ScriptHandler handlers[] = {
    script_handler<impact_sound<false>>("HRTSEQ4::impact_sound"),
    script_handler<impact_sound<false>>("RZRSEQ3::impact_sound"),
    script_handler<impact_sound<true>>("YOKSEQ3::impact_sound"),
    script_handler<grunt>("SHNSEQ2::DO_GRUNT"),
    script_handler<start_smoke>("DNKSEQ3::start_smoke"),
    script_handler<start_sparks>("start_sparks"),
    script_handler<optimal_position>("SET_OPTIMAL_POSITION"),
    script_handler<palette<true>>("set_skeleton_pal"),
    script_handler<palette<false>>("set_my_pal"),
    script_handler<new_position>("__blk576#usea0"),
    script_handler<snap_to_ground>("__blk624#hit_ground"),
    script_handler<burn_palette<true>>("__blk624#set_pal"),
    script_handler<burn_palette<false>>("__blk624#restore_pal"),
    script_handler<win_announce>("win_announce"),
    script_handler<ddt_name>("draw_ddt_name"),
    script_handler<zvel_to_opponent>("__blk1214#set_zvel"),
    script_handler<target_turnbuckle>("tgt_tbukl"),
    script_handler<merge_xvels<0>>("__blk367#merge_xvels"),
    script_handler<merge_xvels<1>>("__blk1445#merge_xvels"),
    script_handler<special_process<0>>("__blk240#fireball"),
    script_handler<special_process<1>>("__blk264#fireball"),
    script_handler<special_process<2>>("__blk1588#do_salt"),
};
}  // namespace

bool apply_bam_reappearance_position(gsp_t *c) { return new_position(c); }

SequenceCallback sequence_callback(uint32_t address)
{
    if (address)
        for (const auto &handler : handlers)
            if (handler.address == address) return handler.invoke;
    return nullptr;
}

void bind_sequence_callbacks(const Symbols &s)
{
    bind_process_lists(s);
    bind_process_ptrs(s);
    bind_sound_effects(s);
    bind_palette_allocation(s);
    bind_quick_object_animation(s);
    a.master = s("MASTER_SOUND_TABLE");
    a.defaults = s("DEFAULT_SOUND_TABLE");
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.no_debris = s("no_debris");
    a.reduce_bog = s("reduce_bog");
    bind_random(s);
    a.frqdeldie = s("FRQDELDIE");
    a.delobjdie = s("DELOBJDIE");
    a.shocking = s("MAYBE_SHOCKING");
    a.body_smoke = s("DNKSEQ3::body_smoke");
    a.smokepuff = s("DNKSEQ3::smokepuff");
    a.hand_sparks = s("hand_sparks");
    a.one_spark = s("one_spark");
    a.smoke_lists = s("smoke_t");
    a.x_tbl = s("__blk1046#x_tbl");
    a.y_tbl = s("__blk1046#y_tbl");
    a.smoke_image = s("CLDB1ORNG");
    a.spark_image = s("SPARK1");
    a.spark_list = s("spark_l");
    a.smoke_made = s("DNKSEQ3::__blk1046#no_flip.after_beginobj");
    a.spark_made = s("DNKSEQ3::__blk1091#no_flip.after_beginobj");
    a.body_wake = s("DNKSEQ3::__blk1041.lp.wake");
    a.puff_wake = s("DNKSEQ3::__blk1046.no_flip.wake");
    a.hands_wake = s("DNKSEQ3::__blk1085.lp.wake");
    a.spark_wake = s("DNKSEQ3::__blk1091.noani.wake");
    a.blue = s("BAMBLU_P");
    a.announce = s("announce_rnd_winner");
    a.move_name = s("MOVE_NAME_ANNC");
    a.ropes[0] = s("vln_right_rope");
    a.ropes[1] = s("vln_left_rope");
    a.opp_xvel[0] = s("__blk367#opp_xvel");
    a.opp_xvel[1] = s("__blk1445#opp_xvel");
    a.spirit_pull = s("SPECIAL::und_spirit_pull");
    a.spirit_push = s("SPECIAL::und_spirit_push");
    a.salt = s("yok_salt_spray");
    for (auto &handler : handlers) handler.address = s(handler.name);
}

bool register_sequence_handlers(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sequence_callbacks(s);
    if (!error.empty()) return false;
    for (const auto &handler : handlers) {
        if (!gsp_native_register_entry(handler.address, handler.legacy_entry, handler.name)) {
            error = std::string("cannot register ") + handler.name;
            return false;
        }
    }
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"DNKSEQ3::body_smoke", body_smoke},
        {"DNKSEQ3::__blk1041.lp.wake", body_smoke_wake},
        {"DNKSEQ3::smokepuff", smokepuff},
        {"DNKSEQ3::__blk1046.no_flip.wake", [](gsp_t *c) { c->pc = a.frqdeldie; return 1; }},
        {"hand_sparks", hand_sparks},
        {"DNKSEQ3::__blk1085.lp.wake", hand_sparks_wake},
        {"one_spark", one_spark},
        {"DNKSEQ3::__blk1091.noani.wake", spark_wake},
    };
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!gsp_native_register_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game

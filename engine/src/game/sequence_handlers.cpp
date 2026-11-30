// The wrestlers' sequence modules (*SEQ*.ASM): the ANI_CODE handlers their scripts call that are not made of the
// move steps (xmoves) - sounds for another wrestler, the smoke and sparks of Doink, and the like.
#include "game/game.h"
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
    uint32_t prcslp, sucide, no_debris, reduce_bog, rndrng0, aniq, frqdeldie, delobjdie, shocking;
    uint32_t body_smoke, smokepuff, hand_sparks, one_spark, smoke_lists, x_tbl, y_tbl, smoke_image, spark_image,
        spark_list;
    uint32_t smoke_made, spark_made, body_wake, puff_wake, hands_wake, spark_wake;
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
    if (HeadButt && (!wrsndx(c, A13, S::HDBUTT_L1) || !wrsndx(c, A13, S::HDBUTT_L2))) return false;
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
bool random_to(gsp_t *c, uint32_t top) { return call(c, a.rndrng0, {{A0, top}}); }                   // RNDRNG0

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
    if (!random_to(c, 3)) return false;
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
    if (!effect_z(c) || !random_to(c, 3)) return 1;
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
    if (!call(c, a.aniq)) return 1;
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
    if (!random_to(c, 0xA)) return 1;
    r[A6] = r[A0] = gsp_sll(c, gsp_sub(c, r[A0], 5, 0), 14);
    if (!random_to(c, 3)) return 1;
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
    if (!effect_object(c, a.spark_made) || !random_to(c, 0xF)) return 1;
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

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
}  // namespace

bool register_sequence_handlers(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    a.master = s("MASTER_SOUND_TABLE");
    a.defaults = s("DEFAULT_SOUND_TABLE");
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.no_debris = s("no_debris");
    a.reduce_bog = s("reduce_bog");
    a.rndrng0 = s("RNDRNG0");
    a.aniq = s("obj_aniq");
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
    if (!error.empty()) return false;
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"HRTSEQ4::impact_sound", entry<impact_sound<false>>},
        {"RZRSEQ3::impact_sound", entry<impact_sound<false>>},
        {"YOKSEQ3::impact_sound", entry<impact_sound<true>>},
        {"SHNSEQ2::DO_GRUNT", entry<grunt>},
        {"DNKSEQ3::start_smoke", entry<start_smoke>},
        {"start_sparks", entry<start_sparks>},
        {"DNKSEQ3::body_smoke", body_smoke},
        {"DNKSEQ3::__blk1041.lp.wake", body_smoke_wake},
        {"DNKSEQ3::smokepuff", smokepuff},
        {"DNKSEQ3::__blk1046.no_flip.wake", [](gsp_t *c) { c->pc = a.frqdeldie; return 1; }},
        {"hand_sparks", hand_sparks},
        {"DNKSEQ3::__blk1085.lp.wake", hand_sparks_wake},
        {"one_spark", one_spark},
        {"DNKSEQ3::__blk1091.noani.wake", spark_wake},
        {"SET_OPTIMAL_POSITION", entry<optimal_position>},
        {"set_skeleton_pal", entry<palette<true>>},
        {"set_my_pal", entry<palette<false>>},
    };
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!gsp_native_register(address, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game

// PROGRESS.ASM: the ladder page's actors and props - the cursors of the head-to-head choice (mk_pcurs), the beaten
// wrestlers lying there (CREATE_OTHER_BODIES) and the animation code of their poses: Fuji, the urn (also Taker's in a match), Doink's water, Bam Bam's smoke, ANIMATE_OBJ.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/crowd_tracks.h"
#include "game/sound_effects.h"
#include "game/progress_ladder.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "xlat/crowd_animation.inc"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace P = eq::plyr;
constexpr uint32_t kUnused = eq::mproc::PDATA + 0x70;  // PDATA+UNUSED: the player whose water it is

struct {
    uint32_t cursors, cursor_table, blue, white, red, wrestler_pal, images, places, shadow,
        animate_process, sucide, fuji_obj, fuji_image, fuji_anim, num_opps, urn_image,
        urn_anim, water_image, water_anim, move_water, prclsp, body_smoke;
} a;

native::Probe cursors("mk_pcurs"), bodies("CREATE_OTHER_BODIES"), lex_body("CREATE_OTHER_BODIES: Lex"),
    animated("ANIMATE_OBJ"), fuji("CREATE_FUJI"), no_fuji("CREATE_FUJI: not one on one"),
    fuji_anim("DO_FUJI"), urn("CREATE_URN"), urn_flipped("CREATE_URN2: flipped"), water("CREATE_WATER"),
    water_start("START_WATER"), water_stop("STOP_WATER"), water_kill("KILL_WATER"), sound("progress sound"),
    smoke("start_smoke: smoke"), no_smoke("start_smoke: none");

template <int... Regs>
void push_sp(gsp_t *c)
{
    for (int reg : {Regs...}) {
        set_stack_pointer(c, stack_pointer(c) - 32);
        wr_long(c, stack_pointer(c), c->r[reg]);
    }
}
template <int... Regs>
void pull_sp(gsp_t *c)
{
    constexpr int regs[] = {Regs...};
    for (int i = static_cast<int>(sizeof...(Regs)) - 1; i >= 0; --i) {
        c->r[regs[i]] = rd_long(c, stack_pointer(c));
        set_stack_pointer(c, stack_pointer(c) + 32);
    }
}
#define KEEP_ALL A0, A1, A2, A4, A5, A6, A7, A8, A9, A10, A11, A14

uint32_t ld(gsp_t *c, uint32_t at) { return load_field(c, at, 1); }

// BEGINOBJ of image a2 at a0 / a1, z a3, DMAWNZ (plus flags), still, no id.
bool still_object(gsp_t *c, uint32_t flags = 0)
{
    auto &r = c->r;
    r[A4] = eq::sys::DMAWNZ | flags;
    r[A5] = r[A6] = r[A7] = 0;
    return call_cpp<begin_object>(c);
}
}  // namespace

// CREATE_OTHER_BODIES: wrestler a2 lying at place a11 (8-on-1): a shadow, then him flipped.
bool create_other_bodies(gsp_t *c)
{
    auto &r = c->r;
    native::hit(bodies);
    push_sp<KEEP_ALL>(c);
    save_register(c, r[B0]);
    r[A3] = r[A2];
    if (r[A3] == 7) {
        native::hit(lex_body);
        r[A3] = 8;
    }
    r[A3] <<= 5;
    r[B0] = ld(c, r[A3] + a.wrestler_pal);
    r[A3] += a.images;
    r[A4] = ld(c, r[A3]);
    r[A3] += 32;
    save_register(c, r[A4]);
    save_register(c, r[B0]);
    r[A4] = (r[A11] << 7) + a.places;
    r[A0] = ld(c, r[A4]);
    r[A4] += 32;
    save_register(c, r[A0]);
    r[A3] = ld(c, r[A4]);
    r[A4] += 32;
    save_register(c, r[A3]);
    r[A3] |= 0x1000;
    r[A1] = ld(c, r[A4]);
    save_register(c, r[A1]);
    r[A2] = a.shadow;
    if (!still_object(c)) return false;
    r[A1] = restore_register(c);
    r[A3] = restore_register(c);
    r[A3] = gsp_sub(c, r[A3], 1, 0) | 0x1000;
    r[A0] = restore_register(c);
    r[B0] = restore_register(c);
    r[A2] = restore_register(c);
    r[A4] = eq::sys::DMAWNZ | D::M_FLIPH;
    r[A5] = r[A6] = r[A7] = 0;
    if (!call_cpp<begin_palette_object>(c)) return false;
    r[B0] = restore_register(c);
    pull_sp<KEEP_ALL>(c);
    return true;
}

namespace {
// ANIMATE_OBJ (a process): object a8 through script a9 (setup_back_anim, JSRP ANIM_CROWD), then DIE.
int animate_object_process(gsp_t *c)
{
    native::hit(animated);
    c->r[A1] = c->r[A9];
    {
        const Frame f(c);
        if (!setup_crowd_animation(c, c->r[A1])) return 1;
    }
    return start_crowd_animation(c, CrowdExit::prop);
}

// A prop at a0 / y z-scaled less dy, just in front of the wrestler, animated by a process (CREATE0 ANIMATE_OBJ).
bool prop(gsp_t *c, uint32_t dy, uint32_t image, uint32_t script)
{
    auto &r = c->r;
    r[A3] = eq::ring::Y_SCALE_MULTIPLIER;
    r[A1] = rd_word(c, r[A13] + P::OBJ_ZPOSINT) * r[A3];
    r[A1] = gsp_sub(c, r[A1], dy, 0);
    r[A3] = gsp_srl(c, ld(c, r[A13] + P::OBJ_ZPOS), 16);
    r[A3] = gsp_add(c, r[A3], 1, 0) | 0x1000;
    r[A2] = image;
    if (!still_object(c)) return false;
    r[A9] = script;
    return create(c, 0, a.animate_process);
}

// CREATE_URN / CREATE_URN2: the urn by the wrestler (the second in front of his hand, by his facing).
template <bool Hand>
bool create_urn(gsp_t *c)
{
    auto &r = c->r;
    native::hit(urn);
    push_sp<KEEP_ALL>(c);
    r[A0] = ld(c, r[A13] + P::OBJ_XPOS);
    if (Hand) {
        r[A1] = 0x26u << 16;
        r[A3] = rd_word(c, r[A13] + P::OBJ_CONTROL) & D::M_FLIPH;
        if (r[A3]) native::hit(urn_flipped);
        else r[A1] = gsp_sub(c, 0, r[A1], 0);
        r[A0] = gsp_add(c, r[A0], r[A1], 0);
    }
    if (!prop(c, (Hand ? 0xC0u : 0x5Au) << 16, a.urn_image, a.urn_anim)) return false;
    pull_sp<KEEP_ALL>(c);
    return true;
}

// CREATE_WATER: Doink's water, its process told whose (PDATA+UNUSED).
bool create_water(gsp_t *c)
{
    auto &r = c->r;
    native::hit(water);
    push_sp<KEEP_ALL>(c);
    r[A0] = gsp_sub(c, ld(c, r[A13] + P::OBJ_XPOS), 10u << 16, 0);
    if (!prop(c, 0x58u << 16, a.water_image, a.water_anim)) return false;
    wr_word(c, r[A0] + kUnused, fighter_word(c, r[A13], FighterWord::roster_slot));
    pull_sp<KEEP_ALL>(c);
    return true;
}

// CREATE_FUJI: one on one, the wrestler steps aside for Fuji and his shadow (FUJI_OBJ; 0 if none).
bool create_fuji(gsp_t *c)
{
    auto &r = c->r;
    push_sp<KEEP_ALL>(c);
    r[A8] = 0;
    r[A1] = gsp_sub(c, rd_word(c, a.num_opps), 1, 0);
    if (r[A1] != 0) native::hit(no_fuji);
    else {
        native::hit(fuji);
        r[A0] = gsp_add(c, ld(c, r[A13] + P::OBJ_XPOS), 30u << 16, 0);
        store_field(c, r[A13] + P::OBJ_XPOS, 1, r[A0]);
        for (bool shadow : {true, false}) {
            r[A0] = gsp_sub(c, ld(c, r[A13] + P::OBJ_XPOS), 80u << 16, 0);
            r[A1] = 240u << 16;
            r[A3] = gsp_srl(c, ld(c, r[A13] + P::OBJ_ZPOS), 16);
            if (shadow) r[A3] = gsp_sub(c, r[A3], 1, 0);
            r[A3] |= 0x1000;
            r[A2] = shadow ? a.shadow : a.fuji_image;
            if (!still_object(c)) return false;
        }
    }
    store_field(c, a.fuji_obj, 1, r[A8]);
    pull_sp<KEEP_ALL>(c);
    return true;
}

// DO_FUJI: Fuji's animation, if he is there.
bool animate_fuji(gsp_t *c)
{
    auto &r = c->r;
    push_sp<A1, A7, A8, A9>(c);
    r[A8] = ld(c, a.fuji_obj);
    set_result_flags(c, r[A8]);
    if (r[A8] != 0) {
        native::hit(fuji_anim);
        r[A9] = a.fuji_anim;
        if (!create(c, 0, a.animate_process)) return false;
    }
    pull_sp<A1, A7, A8, A9>(c);
    return true;
}

// The water's process ids: WATER_PID + its player - 1.
uint32_t water_pid(gsp_t *c, uint32_t parent)
{
    auto &player = c->r[A2];
    player = gsp_sub(c, rd_word(c, parent + kUnused), 1, 0);
    return gsp_add(c, eq::game::WATER_PID, player, 0);
}

// The water object moves left by 1/15 of its distance from the target each tick.
void prepare_water_mover(gsp_t *c, uint32_t parent, uint32_t sprite)
{
    auto &r = c->r;
    native::hit(water_start);
    r[A1] = water_pid(c, parent);
    r[A7] = a.move_water;
    r[A9] = gsp_sub(c, ld(c, sprite + D::OXVAL), 0x240u << 16, 0);
    r[A5] = 15;
    r[A9] = signed_quotient(c, r[A9], r[A5]);
}

bool start_water(gsp_t *c)
{
    prepare_water_mover(c, c->r[A13], c->r[A8]);
    return create_process(c);
}

// MOVE_WATER (a process, SLOOP 1): a8 moved left by a9.
int move_water(gsp_t *c)
{
    const auto saved = read_process_task(c).locals;
    const auto x = gsp_sub(c, ld(c, saved.a8 + D::OXVAL), saved.a9, 0);
    c->r[A1] = x;
    store_field(c, saved.a8 + D::OXVAL, 1, x);
    publish_process_locals(c, saved);
    set_result_flags(c, a.move_water);
    return sleep(c, LoopSleep{a.prclsp}, 1, a.move_water);
}

// STOP_WATER: its mover killed.
bool stop_water(gsp_t *c, uint32_t parent)
{
    native::hit(water_stop);
    c->r[A0] = water_pid(c, parent);
    c->r[A1] = c->r[A0];
    return remove_masked_processes(c);
}

bool kill_water(gsp_t *c, uint32_t sprite)
{
    native::hit(water_kill);
    c->r[A1] = 0xFFFFFFFFu - 399;
    wr_word(c, sprite + D::OXPOS, c->r[A1]);
    return true;
}

template <uint32_t Sound>
bool play(gsp_t *c)
{
    native::hit(sound);
    return call_cpp<play_sound_effect>(c, {{A0, Sound}});
}

// start_smoke: smoke on Bam Bam (RNDPER 100).
bool start_smoke(gsp_t *c)
{
    auto &r = c->r;
    if (!roll_chance(c, 100)) {
        native::hit(no_smoke);
        return true;
    }
    native::hit(smoke);
    r[A10] = r[A13];
    return create(c, 0, a.body_smoke);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}

// ANI_CODE uses the same implementations as callers entering from the machine.
struct PoseEffect {
    const char *symbol;
    LadderPoseCallback invoke;
    gsp_native_fn machine_entry;
    mutable uint32_t address = 0;
};
template<bool (*F)(gsp_t *)>
PoseEffect pose(const char *name)
{
    return {name, [](gsp_t *c) { return call_cpp<F>(c); }, static_cast<gsp_native_fn>(entry<F>)};
}
const PoseEffect poses[] = {
    pose<play<0x41>>("BAM_RISE_SOUND"), pose<start_smoke>("PROGRESS::start_smoke"),
    pose<create_fuji>("CREATE_FUJI"), pose<animate_fuji>("DO_FUJI"),
    pose<create_urn<false>>("CREATE_URN"), pose<create_urn<true>>("CREATE_URN2"),
    pose<create_water>("CREATE_WATER"),
};
} // namespace

bool apply_crowd_prop(gsp_t *c, uint32_t target, uint32_t parent, uint32_t sprite, unsigned caller_slots)
{
    using animation_abi::CrowdCallback;
    switch (static_cast<CrowdCallback>(target)) {
    case CrowdCallback::urn_sound:
    case CrowdCallback::water_sound:
        native::hit(sound);
        return play_fixed_sound(c, target == static_cast<uint32_t>(CrowdCallback::urn_sound) ? 0x40 : 0x3f,
                                caller_slots);
    case CrowdCallback::kill_water:
        return kill_water(c, sprite);
    case CrowdCallback::start_water: {
        prepare_water_mover(c, parent, sprite);
        const auto &r = c->r;
        const ProcessLocals mover{sprite, r[A9], r[A10], r[A11]};
        // GETPRC reads the saved A11 for its exhausted-pool diagnostic.
        return create_child_with_diagnostics(c, parent, r[A1], a.move_water, mover, caller_slots - 1,
                                             mover.a11).has_value();
    }
    case CrowdCallback::stop_water:
        return stop_water(c, parent);
    }
    c->fault = "unknown CANI_CODE callback";
    c->fault_pc = target;
    c->stop = 1;
    return false;
}

// mk_pcurs: the two players' cursors and their digits (BEGINOBJ_TBL), blue / white / red.
bool make_cursors(gsp_t *c)
{
    auto &r = c->r;
    native::hit(cursors);
    push_sp<A8, A9, A10, A11>(c);
    r[A9] = a.cursors;
    r[A10] = a.cursor_table;
    for (;;) {
        r[A0] = ld(c, r[A10]);
        r[A10] += 32;
        if (!r[A0]) break;
        if (!call_cpp<begin_table_object>(c)) return false;
        store_field(c, r[A9], 1, r[A8]);
        r[A9] += 32;
    }
    r[A9] = a.cursors;
    const auto colour = [&](uint32_t palette, std::initializer_list<uint32_t> slots) {
        const auto color = load_palette_color(c, palette);
        for (auto slot : slots) {
            r[A10] = ld(c, r[A9] + slot);
            wr_long(c, r[A10] + D::OPAL, color);
        }
        return true;
    };
    if (!colour(a.blue, {0})) return false;
    r[A9] += 32;
    if (!colour(a.white, {0, 64}) || !colour(a.red, {32})) return false;
    pull_sp<A8, A9, A10, A11>(c);
    return true;
}

LadderPoseCallback ladder_pose_callback(uint32_t address)
{
    for (const auto &effect : poses)
        if (address && effect.address == address) return effect.invoke;
    return nullptr;
}

void bind_ladder_pose_effects(const Symbols &s)
{
    for (auto &effect : poses) effect.address = s(effect.symbol);
    bind_sound_effects(s);
    bind_object_lists(s);
    bind_process_lists(s);
    a.shadow = s("shadow");
    a.animate_process = s("ANIMATE_OBJ");
    a.fuji_obj = s("FUJI_OBJ");
    a.fuji_image = s("FUJI01");
    a.fuji_anim = s("FUJI_ANIM");
    a.num_opps = s("NUM_OPPS");
    a.urn_image = s("BLUURN01");
    a.urn_anim = s("URN_ANIM");
    a.water_image = s("WATER01");
    a.water_anim = s("WATER_ANIM");
    bind_random(s);
    a.body_smoke = s("PROGRESS::body_smoke");
}

void bind_question_cursors(const Symbols &s)
{
    bind_object_lists(s);
    a.cursors = s("pcurs_obj");
    a.cursor_table = s("pcurs_tbl");
    a.blue = s("DPLT_B_P");
    a.white = s("WSF_W_P");
    a.red = s("DPLT_R_P");
}

void bind_ladder_opponent_art(const Symbols &s)
{
    bind_object_lists(s);
    bind_palette_allocation(s);
    a.shadow = s("shadow");
    a.wrestler_pal = s("__blk462#wrestler_pal");
    a.images = s("WHICH_WRESTLER_IMAGE");
    a.places = s("WHERE_TEMP_WRESTLER");
}

bool register_progress_effects(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_ladder_pose_effects(s);
    bind_question_cursors(s);
    bind_ladder_opponent_art(s);
    a.sucide = s("SUCIDE");
    a.move_water = s("MOVE_WATER");
    a.prclsp = s("PRCLSP");
    if (!error.empty()) return false;
    for (const auto &effect : poses) {
        if (!register_native_entry(effect.address, effect.machine_entry, effect.symbol)) {
            error = std::string("cannot register ") + effect.symbol;
            return false;
        }
    }
    using animation_abi::CrowdCallback;
    struct Entry { const char *name; uint32_t address; gsp_native_fn fn; };
    const Entry entries[] = {
        {"mk_pcurs", s("mk_pcurs"), entry<make_cursors>},
        {"CREATE_OTHER_BODIES", s("CREATE_OTHER_BODIES"), entry<create_other_bodies>},
        {"ANIMATE_OBJ", a.animate_process, animate_object_process},
        {"URN_SOUND", uint32_t(CrowdCallback::urn_sound), entry<play<0x40>>},
        {"KILL_WATER", uint32_t(CrowdCallback::kill_water),
         [](gsp_t *c) { return kill_water(c, c->r[A8]) && !c->stop ? returns(c) : 1; }},
        {"START_WATER", uint32_t(CrowdCallback::start_water), entry<start_water>},
        {"MOVE_WATER", a.move_water, move_water},
        {"STOP_WATER", uint32_t(CrowdCallback::stop_water),
         [](gsp_t *c) { return stop_water(c, c->r[A13]) && !c->stop ? returns(c) : 1; }},
        {"WATER_SOUND", uint32_t(CrowdCallback::water_sound), entry<play<0x3F>>},
        {"PROGRESS::ANIMATE_OBJ.after_anim_crowd", legacy_crowd_return(CrowdExit::prop),
         [](gsp_t *c) { return die(c, a.sucide); }},
    };
    if (!error.empty()) return false;
    for (const auto &[name, address, fn] : entries) {
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

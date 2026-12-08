// LIFEBAR.ASM initializes life and combo meters and runs the timeout and disqualification banners.
#include "game/palette.h"
#include "game/cmos.h"
#include "game/crowd_tracks.h"
#include "game/lifebar.h"
#include "game/training.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace L = eq::lifebar_asm;
namespace P = eq::plyr;
namespace S = eq::sys;
constexpr uint32_t PLT_TURBO = 0x20;      // LIFEBAR.ASM: PLT_CLIFE+10h
constexpr uint32_t TURBO_MAX = 84u << 8;  // LIFEBAR.ASM

struct {
    uint32_t life, speed, timers, meters, names, p1rounds, p2rounds, red_bar, super_palette, size_bars,
        flash_flags;
    uint32_t prcslp, sucide, prclsp_loop;
} a;

native::Probe p_speed_bad("init_life_data: speed adjustment out of range"),
    p_name_left("init_wres_life_data: left name"), p_name_right("init_wres_life_data: right name"),
    p_red_left("init_rnd_life_data: left bar red"), p_red_right("init_rnd_life_data: right bar red"),
    p_halve("halve_combo_meter");

uint32_t my(gsp_t *c, uint32_t field) { return rd_word(c, c->r[A13] + field); }

// SLEEP n: MOVI n,a0 / CALLA PRCSLP.
int sleep_for(gsp_t *c, uint32_t ticks, uint32_t wake)
{
    set_result_flags(c, ticks);
    return sleep(c, a.prcslp, ticks, wake);
}

// draw_combo_meter: combo bar a8 at size a2 (life data a5, side a1); stops its flashing.
bool draw_combo(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, r[A5] + L::PLT_COMBO_SIZE, r[A2]);
    r[A2] = gsp_add(c, gsp_sll(c, r[A2], 5), a.size_bars, 0);
    r[A0] = rd_long(c, r[A2]);
    set_result_flags(c, r[A0]);
    wr_long(c, r[A8] + D::ODOFF, rd_long(c, r[A0] + S::IANIOFF));
    wr_long(c, r[A8] + D::OSAG, rd_long(c, r[A0] + S::ISAG));
    wr_long(c, r[A8] + D::OSIZE, rd_long(c, r[A0] + S::ISIZEX));
    const auto a0 = r[A0], a1 = r[A1];
    set_stack_pointer(c, stack_pointer(c) - 64);  // PUSH a0,a1
    r[A0] = gsp_add(c, gsp_sll(c, r[A1], 4), a.flash_flags, 0);
    r[A2] = 0;
    c->z = 1;
    wr_word(c, r[A0], 0);
    r[A1] = gsp_add(c, r[A1], G::FLASH_COMBO_PID, 0);
    r[A0] = r[A1];
    r[A1] = 0xFFFFFFFFu;
    set_result_flags(c, r[A1]);
    const bool ok = call_cpp<remove_masked_processes>(c);
    set_stack_pointer(c, stack_pointer(c) + 64);
    r[A1] = a1;
    r[A0] = a0;
    if (!ok) return false;
    r[A1] = gsp_sll(c, r[A1], D::B_FLIPH);
    r[A14] = rd_word(c, r[A0] + S::ICTRL) | r[A1] | 0x8000u | S::DMAWNZ;
    c->z = r[A14] == 0;
    wr_word(c, r[A8] + D::OCTRL, r[A14]);
    const auto color = load_palette_color(c, a.super_palette);
    wr_word(c, r[A8] + D::OPAL, color);
    return true;
}

// zero_combo_meter: side a1's combo bar (life data of player a11) empty.
bool zero_combo(gsp_t *c)
{
    auto &r = c->r;
    r[A9] = gsp_add(c, r[A1] * L::MD_SIZE, a.meters, 0);
    r[A8] = rd_long(c, r[A9] + L::MD_COMBO);
    r[A5] = gsp_add(c, gsp_sll(c, r[A11], 6), a.life, 0);
    // In training every combo path draws the full meter (the number and the picture agree).
    r[A2] = training_match() ? uint32_t(kFullCombo) : 0;
    c->z = 1;
    return draw_combo(c);
}

bool clear_combo(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = my(c, P::PLYR_SIDE);
    set_result_flags(c, r[A11] = my(c, P::PLYRNUM));
    return zero_combo(c);
}

bool halve_combo(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_halve);
    r[A1] = my(c, P::PLYR_SIDE);
    r[A11] = my(c, P::PLYRNUM);
    r[A9] = gsp_add(c, r[A1] * L::MD_SIZE, a.meters, 0);
    r[A8] = rd_long(c, r[A9] + L::MD_COMBO);
    r[A5] = gsp_add(c, gsp_sll(c, r[A11], 6), a.life, 0);
    r[A2] = training_match() ? uint32_t(kFullCombo) : 10;
    return draw_combo(c);
}


// init_life_data: the damage speed from the game's setting (1-5, else 3), everyone's life and turbo full.
bool init_life(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJSPEED}})) return false;
    gsp_sub(c, r[A0], 1, 0);
    bool bad = static_cast<int32_t>(r[A0]) < 1;
    if (!bad) {
        gsp_sub(c, r[A0], 5, 0);
        bad = static_cast<int32_t>(r[A0]) > 5;
    }
    if (bad) {
        native::hit(p_speed_bad);
        set_result_flags(c, r[A0] = 3);
    }
    r[A0] = gsp_add(c, gsp_sll(c, r[A0], 5), a.timers - 0x20, 0);
    r[A1] = rd_long(c, r[A0]);
    wr_long(c, a.speed, r[A1]);
    r[A1] = a.life;
    r[A2] = L::LIFE_MAX;
    r[A3] = TURBO_MAX;
    r[A4] = 0;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        wr_word(c, r[A1] + L::PLT_LIFE, r[A2]);
        wr_word(c, r[A1] + PLT_TURBO, r[A3]);
        wr_word(c, r[A1] + L::PLT_CLIFE, r[A4]);
        wr_word(c, r[A1] + L::PLT_COMBO_SIZE, r[A4]);
        r[A1] = gsp_add(c, r[A1], L::PLT_SIZE, 0);
    }
    return true;
}


} // namespace

// init_wres_life_data (a13, a wrestler coming in): his life, turbo and combo; his name on a meter aimed at him.
bool init_wrestler_life(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = gsp_add(c, gsp_sll(c, my(c, P::PLYRNUM), 6), a.life, 0);
    r[A2] = L::LIFE_MAX;
    r[A3] = TURBO_MAX;
    r[A4] = training_match() ? uint32_t(kFullCombo) : 0;  // the training meter is full when the fighter appears
    wr_word(c, r[A1] + L::PLT_LIFE, r[A2]);
    wr_word(c, r[A1] + PLT_TURBO, r[A3]);
    wr_word(c, r[A1] + L::PLT_CLIFE, r[A2]);
    wr_word(c, r[A1] + L::PLT_COMBO_SIZE, r[A4]);
    r[A1] = my(c, P::PLYRNUM);
    r[A5] = a.meters;
    r[A14] = rd_word(c, r[A5] + L::MD_LINK);
    if (gsp_sub(c, r[A14], r[A1], 0)) {
        r[A5] = gsp_add(c, r[A5], L::MD_SIZE, 0);
        r[A14] = rd_word(c, r[A5] + L::MD_LINK);
        if (gsp_sub(c, r[A14], r[A1], 0)) return true;
        native::hit(p_name_right);
    } else
        native::hit(p_name_left);
    r[A1] = gsp_add(c, gsp_sll(c, r[A1], 5), a.names, 0);
    r[A0] = rd_long(c, r[A1]);
    r[A8] = rd_long(c, r[A5] + L::MD_NAME);
    return call_cpp<replace_sprite_image>(c);
}

// init_rnd_life_data: life full again; the bar of a side that has won a round red.
bool init_round_life(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = a.life;
    r[A2] = L::LIFE_MAX;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        wr_word(c, r[A1] + L::PLT_LIFE, r[A2]);
        wr_word(c, r[A1] + L::PLT_CLIFE, r[A2]);
        r[A1] = gsp_add(c, r[A1], L::PLT_SIZE, 0);
    }
    const auto red = load_palette_color(c, a.red_bar);
    r[A1] = a.meters;
    for (const auto rounds : {a.p2rounds, a.p1rounds}) {
        set_result_flags(c, r[A14] = rd_word(c, rounds));
        if (r[A14]) {
            native::hit(rounds == a.p2rounds ? p_red_left : p_red_right);
            r[A8] = rd_long(c, r[A1] + L::MD_LIFE);
            wr_word(c, r[A8] + D::OPAL, red);
        }
        if (rounds == a.p2rounds) r[A1] = gsp_add(c, r[A1], L::MD_SIZE, 0);
    }
    return true;
}

namespace {
// clear_lifebar (a13): his life gone, the meter redrawn.
bool clear_life(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = gsp_add(c, gsp_sll(c, my(c, P::PLYRNUM), 6), a.life, 0);
    r[A14] = 0;
    c->z = 1;
    wr_word(c, r[A0] + L::PLT_LIFE, 0);
    r[A0] = my(c, P::PLYR_SIDE);
    return call_cpp<update_health_sprite>(c);
}

// ---- CREATE_TIMEOUT, CREATE_DISQUAL: the banner rises, flashes four times and stays until the next round ----

struct {
    uint32_t image[2], dissolve[2], flash[2], made[2], start_wake[2];
    uint32_t copy_up, move_up, match_time, deleted, stopped_wake, look_wake;
} b;  // [0] time out, [1] disqualification
native::Probe p_banner("banner: rises"), p_banner_flash("banner: flash"), p_banner_next_round("banner: next round"),
    p_banner_wait("banner: waits for the next round"), p_banner_gone("banner: removed");

// BEGINOBJ / DELOBJA8 log their caller's address: the original's return is on the stack while they run.
bool begin_object_from(gsp_t *c, uint32_t back)
{
    push_word(c, back);
    const bool ok = begin_object(c);
    pop_word(c);
    return ok;
}

int banner_gone(gsp_t *c)
{
    native::hit(p_banner_gone);
    push_word(c, b.deleted);
    const bool ok = delete_object(c, c->r[A8]);
    pop_word(c);
    return ok ? die(c, a.sucide) : 1;
}

bool next_round(gsp_t *c)
{
    auto &r = c->r;
    set_result_flags(c, r[A0] = rd_long(c, b.match_time));
    return !gsp_sub(c, r[A0], 0x90009, 0);
}

// LOOK_FOR_IT: every 2 ticks, a9 times, until the clock is reset for the next round.
int look_for_round(gsp_t *c)
{
    native::hit(p_banner_wait);
    return sleep_for(c, 2, b.look_wake);
}
int banner_look(gsp_t *c)
{
    if (next_round(c)) {
        native::hit(p_banner_next_round);
        return banner_gone(c);
    }
    if (--c->r[A9]) return look_for_round(c);
    return banner_gone(c);
}

// LOOP_TIMEOUT / LOOP_DISQUAL: carry the remaining flashes across the animation.
int banner_flash(gsp_t *c, unsigned kind)
{
    auto &r = c->r;
    native::hit(p_banner_flash);
    const auto remaining = r[A4];
    r[A1] = b.flash[kind];
    {
        const Frame f(c);
        if (!setup_crowd_animation(c, b.flash[kind])) return 1;
    }
    return start_crowd_animation(c, kind ? CrowdExit::disqual_banner : CrowdExit::timeout_banner, remaining);
}

// The banner stops; the effects die (KILALL FX_PID).
int banner_stopped(gsp_t *c, unsigned kind)
{
    auto &r = c->r;
    r[A0] = 0;
    c->z = 1;
    wr_long(c, r[A8] + D::OYVEL, 0);
    r[A0] = G::FX_PID;
    r[A1] = 0;
    set_result_flags(c, r[A1] = ~r[A1]);
    if (!call_cpp<remove_masked_processes>(c)) return 1;
    if (kind == 0) return sleep_for(c, 10, b.stopped_wake);
    r[A4] = 4;
    return banner_flash(c, kind);
}

// CREATE_TIMEOUT / CREATE_DISQUAL (process): the sound, the banner object moving up with its dissolving copy (the
// time out's carried up by HAVE_TO_MOVE_IT_TO too).
int banner(gsp_t *c, unsigned kind)
{
    auto &r = c->r;
    native::hit(p_banner);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xC4}})) return 1;
    r[A0] = 0x00C80000u;  // [200,0]
    r[A1] = 0x012C0000u;  // [300,0]
    r[A2] = b.image[kind];
    r[A3] = 0x1799;
    r[A4] = S::DMAWNZ | D::M_3D | D::M_SCRNREL;
    r[A5] = r[A6] = r[A7] = 0;
    c->z = 1;
    if (!begin_object_from(c, b.made[kind])) return 1;
    r[A0] = gsp_sub(c, 0, 0x00040000u, 0);  // MOVI YSPEED / NEG
    wr_long(c, r[A8] + D::OYVEL, r[A0]);
    r[A9] = b.dissolve[kind];
    r[A11] = 12;
    r[A10] = b.image[kind];
    if (!create(c, G::FX_PID, b.copy_up)) return 1;
    if (kind == 0 && !create(c, G::FX_PID, b.move_up)) return 1;
    return sleep_for(c, 50, b.start_wake[kind]);
}

// HAVE_TO_MOVE_IT_TO (process, a8 the object): its y velocity added every tick (SLOOP 1).
int move_up(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = rd_long(c, r[A8] + D::OYVEL);
    r[A2] = gsp_add(c, rd_long(c, r[A8] + D::OYVAL), r[A1], 0);
    wr_long(c, r[A8] + D::OYVAL, r[A2]);
    return sleep(c, LoopSleep{a.prclsp_loop}, 1, b.move_up);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
}  // namespace

// JRUC LOOK_FOR_IT (a9 set): CREATE_PERFECT and CREATE_DOUBLE end as the banners do.
bool clear_wrestler_combo(gsp_t *c) { return clear_combo(c); }
bool clear_combo_from_registers(gsp_t *c) { return zero_combo(c); }

void reset_combo_display(gsp_t *c, uint32_t side, uint32_t number, uint32_t owner)
{
    const auto sprite = rd_long(c, a.meters + side * L::MD_SIZE + L::MD_COMBO);
    // In training the meter is full, so the sprite is the full-size picture, not the empty one.
    const auto image = rd_long(c, a.size_bars + (training_match() ? uint32_t(kFullCombo) << 5 : 0));
    wr_word(c, a.life + number * L::PLT_SIZE + L::PLT_COMBO_SIZE,
            training_match() ? uint32_t(kFullCombo) : 0);
    wr_long(c, sprite + D::ODOFF, rd_long(c, image + S::IANIOFF));
    wr_long(c, sprite + D::OSAG, rd_long(c, image + S::ISAG));
    wr_long(c, sprite + D::OSIZE, rd_long(c, image + S::ISIZEX));
    wr_word(c, a.flash_flags + 16 * side, 0);
    remove_processes_by_id(c, owner, G::FLASH_COMBO_PID + side);
    wr_word(c, sprite + D::OCTRL, rd_word(c, image + S::ICTRL) | (side << D::B_FLIPH) | 0x8000u | S::DMAWNZ);
    wr_word(c, sprite + D::OPAL, load_palette_color(c, a.super_palette));
}

int look_for_next_round(gsp_t *c) { return look_for_round(c); }

// The end of a banner's flash (ANIM_CROWD's RETP): PULLP a4, four flashes unless the next round has begun, then
// LOOK_FOR_IT with a9 = 110-(3*18).
int resume_banner(gsp_t *c, unsigned kind, uint32_t remaining)
{
    auto &r = c->r;
    if (next_round(c)) {
        native::hit(p_banner_next_round);
        return banner_gone(c);
    }
    c->r[A12] += 32;
    set_result_flags(c, r[A4] = remaining);
    if (--r[A4]) return banner_flash(c, kind);
    set_result_flags(c, r[A9] = 110 - 3 * 18);
    return look_for_round(c);
}

bool initialize_match_health(gsp_t *c) { return init_life(c); }
bool clear_wrestler_lifebar(gsp_t *c) { return clear_life(c); }

void bind_starting_health(const Symbols &s)
{
    a.life = s("life_data");
    a.speed = s("speed_adjustment");
    a.timers = s("__blk201#timer_table");
}

void bind_round_life(const Symbols &s)
{
    bind_palette_allocation(s);
    bind_starting_health(s);
    a.meters = s("meter_data");
    a.p1rounds = s("p1rounds");
    a.p2rounds = s("p2rounds");
    a.red_bar = s("FYL2RD_P");
}

void bind_combo_display(const Symbols &s)
{
    bind_process_lists(s);
    bind_round_life(s);
    a.super_palette = s("SUPER_P");
    a.size_bars = s("WHICH_SIZE_BAR");
    a.flash_flags = s("COMBO_FLASH_FLAG");
}

void bind_wrestler_life(const Symbols &s)
{
    a.life = s("life_data");
    a.meters = s("meter_data");
    a.names = s("LIFEBAR::name_tbl");
    bind_image_change(s);
}

bool register_lifebar_messages(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_combo_display(s);
    bind_wrestler_life(s);
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.prclsp_loop = s("PRCLSP");
    b = {{s("TIMEEX09"), s("DISQUA09")},
         {s("TIMEOUT_DISSOLVE_ANIM"), s("DISQUAL_DISSOLVE_ANIM")},
         {s("TIMEOUT_FLASH_ANIM"), s("DISQUAL_FLASH_ANIM")},
         {s("LIFEBAR::CREATE_TIMEOUT.after_beginobj"), s("LIFEBAR::CREATE_DISQUAL.after_beginobj")},
         {s("LIFEBAR::CREATE_TIMEOUT.wake1"), s("LIFEBAR::CREATE_DISQUAL.wake")},
         s("COPY_OBJ_AND_MOVE_UP"),
         s("HAVE_TO_MOVE_IT_TO"),
         s("match_time"),
         s("LIFEBAR::JUMP_OUT.after_delobja8"),
         s("LIFEBAR::CREATE_TIMEOUT.wake2"),
         s("LIFEBAR::LOOK_FOR_IT.wake")};
    if (!error.empty()) return false;
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"init_life_data", entry<init_life>},
        {"init_wres_life_data", entry<init_wrestler_life>},
        {"init_rnd_life_data", entry<init_round_life>},
        {"clear_lifebar", entry<clear_life>},
        {"zero_combo_meter", entry<zero_combo>},
        {"draw_combo_meter", entry<draw_combo>},
        {"clear_combo_meter", entry<clear_combo>},
        {"halve_combo_meter", entry<halve_combo>},
        {"CREATE_TIMEOUT", [](gsp_t *c) { return banner(c, 0); }},
        {"CREATE_DISQUAL", [](gsp_t *c) { return banner(c, 1); }},
        {"LIFEBAR::CREATE_TIMEOUT.wake1", [](gsp_t *c) { return banner_stopped(c, 0); }},
        {"LIFEBAR::CREATE_DISQUAL.wake", [](gsp_t *c) { return banner_stopped(c, 1); }},
        {"LIFEBAR::CREATE_TIMEOUT.wake2", [](gsp_t *c) { c->r[A4] = 4; return banner_flash(c, 0); }},
        {"LIFEBAR::LOOK_FOR_IT.wake", banner_look},
        {"HAVE_TO_MOVE_IT_TO", move_up},
    };
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return register_combat_messages(sym, error);
}
}  // namespace wwf::game

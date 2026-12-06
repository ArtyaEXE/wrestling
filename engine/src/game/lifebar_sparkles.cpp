// LIFEBAR.ASM: the end of a round on screen - the round and winner plates sliding in, the round's WWF icon (its glow
// and sparkles), PERFECT and DOUBLE, their dissolving copies, and the sparkles over the WrestleMania logo.
#include "game/fighter_motion.h"
#include "game/animation_legacy.h"
#include "game/crowd_tracks.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

#include <utility>
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace M = eq::mproc;
namespace P = eq::plyr;
namespace S = eq::sys;
constexpr uint32_t kDma = S::DMAWNZ | D::M_3D | D::M_SCRNREL;
constexpr uint32_t kPlates = G::CLSNEUT | G::TYPTEXT | G::SUBMES1;
constexpr uint32_t pos(int32_t whole) { return static_cast<uint32_t>(whole) << 16; }  // [n,0]

struct {
    uint32_t prcslp, prclsp, sucide, reduce_bog, worldtly, zflip, p1rounds, p2rounds, perfect_wins;
    uint32_t count_proc, count, rounds, names;
    uint32_t mvebar_r, mvebar_b, plate_r, plate_b, logo_r, logo_b, name_palette, icon, icon_anim;
    uint32_t sparkle_image, where_sparkle, which_sparkle, perfect, perfect_dissolve, perfect_flash, doubled,
        double_flash, perfect_glints, mania_glints;
    uint32_t glow, maybe_sparkle, icon_sparkle, copy_up, kill_each, start_sparkle, sprinkle, create_double,
        random_sparkle, next_sparkle;
    // Original callers of sprite creation, timed animations and deletion.
    uint32_t top_text, top_bar, bot_name, bot_plate, bot_logo, icon_made, bar_made;
    std::array<uint32_t, 4> slide_returns;
    uint32_t sparkle_made, sparkle_gone, perfect_made, double_made, copy_made, back_gone, normal_gone, start_made, start_gone;
    uint32_t icon_wake, glow_wake, maybe_wake, perfect_wake, copy_wake, back_wake, normal_wake, random_wake;
} a;

native::Probe p_top("CREATE_END_ROUND_TOP"), p_top_left("CREATE_END_ROUND_TOP: winner on the left"),
    p_bot("CREATE_END_ROUND_BOT"), p_icon("CREATE_END_ROUND_ICON"), p_counter("CREATE_END_ROUND_ICON: counter woken"),
    p_second("CREATE_END_ROUND_ICON: second round won"), p_behind("CREATE_END_ROUND_ICON: behind the ring"),
    p_others("FIND_ANY_OTHERS: icon woken"), p_glow("MAKE_ICON_GLOW"), p_maybe("MAYBE_A_SPARKLE"),
    p_sparkle("ICON_SPARKLE"), p_sparkle_bog("ICON_SPARKLE: reduce_bog"), p_perfect("CREATE_PERFECT"),
    p_perfect_none("CREATE_PERFECT: timer message up"), p_perfect_rise("CREATE_PERFECT: rising"),
    p_double("CREATE_PERFECT: double"), p_double_plate("CREATE_DOUBLE"), p_copy("COPY_OBJ_AND_MOVE_UP: a copy"),
    p_back("KILL_THEM_EVENTUALLY_EACH: dissolves"), p_normal("KILL_THEM_EVENTUALLY_EACH: plain"),
    p_random("RANDOM_SPARKLE: a sparkle"), p_random_busy("RANDOM_SPARKLE: one still going"),
    p_glint("SPRINKLE_GLINTS: a glint"), p_start("START_SPARKLE");

uint32_t data(gsp_t *c, uint32_t offset) { return c->r[A13] + M::PDATA + offset; }

void push_local(gsp_t *c, uint32_t value)
{
    c->r[A12] -= c->fs[1];
    store_field(c, c->r[A12], 1, value);
}
uint32_t pull_local(gsp_t *c)
{
    const auto value = load_field(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    set_result_flags(c, value);
    return value;
}

int sleep_for(gsp_t *c, uint32_t ticks, uint32_t wake)  // SLEEP (MOVI)
{
    set_result_flags(c, ticks);
    return sleep(c, a.prcslp, ticks, wake);
}

// CALLA RNDRNG0: a0 = a random number 0..a0.

// CALLA EXISTP with a0 = id, a1 = mask: a0 the process (Z: none).
uint32_t exists(gsp_t *c, uint32_t id, uint32_t mask)
{
    c->r[A0] = id;
    c->r[A1] = mask;
    const Frame f(c);
    return find_other_process(c, id, mask);
}

// [MMTM SP,a0-a7(,a9)] CALLA BEGINOBJ(P) [MMFM]: the object in a8; BEGINOBJ logs its caller's address.
bool make_object(gsp_t *c, uint32_t back, int saved, bool palette = false)
{
    auto &r = c->r;
    static constexpr int regs[] = {A0, A1, A2, A3, A4, A5, A6, A7, A9};
    uint32_t keep[9];
    for (int i = 0; i < saved; ++i) keep[i] = r[regs[i]];
    set_stack_pointer(c, stack_pointer(c) - saved * 32);
    push_word(c, back);
    const bool ok = palette ? begin_palette_object(c) : begin_object(c);
    pop_word(c);
    set_stack_pointer(c, stack_pointer(c) + saved * 32);
    for (int i = 0; i < saved; ++i) r[regs[i]] = keep[i];
    return ok;
}

int delete_and_die(gsp_t *c, uint32_t back)
{
    push_word(c, back);
    const bool ok = delete_object(c, c->r[A8]);
    pop_word(c);
    return ok ? die(c, a.sucide) : 1;
}

int flash(gsp_t *c, uint32_t script, CrowdExit exit)
{
    c->r[A1] = script;
    {
        const Frame f(c);
        if (!setup_crowd_animation(c, script)) return 1;
    }
    return start_crowd_animation(c, exit);
}

int slide(gsp_t *c, RoundSlideExit exit)
{
    return start_end_slide(c, exit, {Process(c).base, current_process_locals(c)});
}

bool right_side(gsp_t *c)  // MOVE A11,A11 / JRNZ: the winner's side 1
{
    set_result_flags(c, c->r[A11]);
    return c->r[A11] != 0;
}

// The plates' end x in PDATA+100H (the text) and the bar's in PDATA+120H, from the winner's side.
// CREATE_END_ROUND_TOP (process; a9 the round (0-2: first fall, second fall, match), a11 the winner's side).
int round_top(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_top);
    r[A9] = gsp_add(c, gsp_sll(c, r[A9], 5), a.rounds, 0);
    r[A2] = rd_long(c, r[A9]);
    r[A1] = 0;
    wr_long(c, data(c, 140), 0);  // (140 decimal, as in the original)
    r[A1] = pos(30 + 150 + 4);
    r[A0] = pos(400 + 10 + 150 + 4);
    r[A4] = kDma;
    if (!right_side(c)) {
        native::hit(p_top_left);
        r[A1] = pos(400 - 30 - 150);
        r[A0] = pos(0 - 10 - 150);
    }
    wr_long(c, data(c, 0x100), r[A1]);
    r[A1] = pos(80);
    r[A3] = 0x1803;
    r[A5] = kPlates;
    r[A6] = r[A7] = 0;
    c->z = 1;
    if (!make_object(c, a.top_text, 8)) return 1;
    r[A9] = r[A8];
    r[A1] = pos(30 + 4);
    r[A0] = pos(400 + 10 + 4);
    r[A2] = a.mvebar_r;
    r[A4] = kDma;
    if (!right_side(c)) {
        r[A1] = pos(400 - 30);
        r[A0] = pos(0 - 10);
        r[A4] = kDma | D::M_FLIPH;
        r[A2] = a.mvebar_b;
    }
    wr_long(c, data(c, 0x120), r[A1]);
    r[A1] = pos(80);
    r[A3] = 0x1800;
    if (!make_object(c, a.top_bar, 9)) return 1;
    r[A0] = 0;
    c->z = 1;
    wr_long(c, data(c, 0x140), 0);
    return slide(c, RoundSlideExit::top);
}

// CREATE_END_ROUND_BOT (process; a10 the winner, a11 his side): his big name, its plate and the logo.
int round_bottom(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_bot);
    r[A2] = gsp_add(c, gsp_sll(c, fighter_word(c, r[A10], FighterWord::character), 5), a.names, 0);
    r[A2] = rd_long(c, r[A2]);
    r[A1] = pos(30 + 150 + 4);
    r[A0] = pos(400 + 10 + 150 + 4);
    r[A4] = kDma;
    if (!right_side(c)) {
        r[A1] = pos(400 - 30 - 150);
        r[A0] = pos(0 - 10 - 150);
    }
    wr_long(c, data(c, 0x100), r[A1]);
    r[A1] = pos(80 + 25);
    r[A3] = 0x1802;
    r[A5] = kPlates;
    r[A6] = r[A7] = 0;
    c->z = 1;
    r[B0] = a.name_palette;
    if (!make_object(c, a.bot_name, 8, true)) return 1;
    r[A9] = r[A8];
    r[A1] = pos(30 + 4);
    r[A2] = a.plate_r;
    r[A0] = pos(400 + 10 + 4);
    if (!right_side(c)) {
        r[A1] = pos(400 - 30);
        r[A0] = pos(0 - 10);
        r[A2] = a.plate_b;
        r[A4] = kDma | D::M_FLIPH;
    }
    wr_long(c, data(c, 0x120), r[A1]);
    wr_long(c, data(c, 0x140), r[A1]);
    r[A1] = pos(80);
    r[A3] = gsp_sub(c, r[A3], 1, 0);
    if (!make_object(c, a.bot_plate, 9)) return 1;
    const auto plate = r[A8];
    set_stack_pointer(c, stack_pointer(c) - 32);  // PUSH A8
    r[A4] = kDma;
    r[A2] = a.logo_r;
    if (!right_side(c)) r[A2] = a.logo_b;
    r[A3] = gsp_add(c, r[A3], 1, 0);
    const bool ok = make_object(c, a.bot_logo, 0);
    set_stack_pointer(c, stack_pointer(c) + 32);
    if (!ok) return 1;
    r[A10] = r[A8];
    r[A8] = plate;
    return slide(c, RoundSlideExit::bottom);
}

// FIND_ANY_OTHERS (a1 = the icon's process id): the side's earlier icon wakes now.
void wake_other_icon(gsp_t *c)
{
    auto &r = c->r;
    const auto a1 = r[A1];
    set_stack_pointer(c, stack_pointer(c) - 32);  // PUSH A1
    if (exists(c, a1, 0xFFFFFFFFu) != 0) {
        native::hit(p_others);
        set_process_ticks(c, r[A0], r[A1] = 1);
    }
    set_stack_pointer(c, stack_pointer(c) + 32);
    r[A1] = a1;
}

// The bar under the icon (end x PDATA+120H, start x kept at PDATA+160H); its z: in front of the ring or behind it.
bool icon_z(gsp_t *c, uint32_t front, uint32_t behind)
{
    auto &r = c->r;
    r[A3] = front;
    r[A5] = rd_long(c, a.worldtly);
    r[A6] = rd_long(c, a.zflip);
    gsp_sub(c, r[A5], r[A6], 0);
    if (static_cast<int32_t>(r[A5]) < static_cast<int32_t>(r[A6])) {
        native::hit(p_behind);
        r[A3] = behind;
    }
    return true;
}

// CREATE_END_ROUND_ICON (process; a11 the winner's side): the round's WWF icon slides in with its bar, the side's
// other icon wakes, the bar slides back out, the icon glows and sparkles.
int round_icon(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_icon);
    set_result_flags(c, r[A0] = rd_long(c, a.count_proc));
    if (r[A0]) {
        native::hit(p_counter);
        r[A14] = 0;
        c->z = 1;
        wr_word(c, a.count, 0);
        set_process_ticks(c, r[A0], r[A14] = 1);
    }
    r[B0 + 4] = pos(332 + 30);
    r[B0 + 5] = pos(400 - 332 - 30);
    r[B0 + 6] = pos(332);
    r[B0 + 7] = pos(400 - 332);
    r[A1] = rd_word(c, a.p1rounds);
    if (right_side(c)) r[A1] = rd_word(c, a.p2rounds);
    if (gsp_sub(c, r[A1], 1, 0)) {
        native::hit(p_second);
        r[B0 + 4] = pos(292 + 30);
        r[B0 + 5] = pos(400 - 292 - 30);
        r[B0 + 6] = pos(292);
        r[B0 + 7] = pos(400 - 292);
    }
    r[A1] = 0;
    wr_long(c, data(c, 140), 0);  // (140 decimal, as in the original)
    r[A2] = a.icon;
    r[A1] = r[B0 + 4];
    r[A0] = pos(400 + 10 + 150);
    r[A4] = kDma;
    if (!right_side(c)) {
        r[A1] = r[B0 + 5];
        r[A0] = pos(0 - 10 - 150);
    }
    wr_long(c, data(c, 0x100), r[A1]);
    r[A1] = pos(54);
    icon_z(c, 0x1800 + 200, 200);
    r[A4] = kDma;
    r[A5] = G::TYPWWFICON;
    r[A6] = r[A7] = 0;
    c->z = 1;
    if (!make_object(c, a.icon_made, 9)) return 1;
    r[A9] = r[A8];
    r[A1] = r[B0 + 6];
    r[A0] = pos(400 + 10);
    r[A2] = a.mvebar_r;
    r[A4] = kDma;
    if (!right_side(c)) {
        r[A1] = r[B0 + 7];
        r[A0] = pos(0 - 10);
        r[A4] = kDma | D::M_FLIPH;
        r[A2] = a.mvebar_b;
    }
    wr_long(c, data(c, 0x120), r[A1]);
    wr_long(c, data(c, 0x160), r[A0]);
    r[A1] = pos(54);
    icon_z(c, 0x1800 + 199, 199);
    r[A5] = kPlates;
    r[A6] = r[A7] = 0;
    c->z = 1;
    if (!make_object(c, a.bar_made, 8)) return 1;
    return slide(c, RoundSlideExit::icon_entered);
}

int icon_in(gsp_t *c) { return sleep_for(c, 20, a.icon_wake); }

int icon_wait(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = gsp_add(c, G::ICON_PID, r[A11], 0);
    {
        const Frame f(c);
        wake_other_icon(c);
    }
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x4D}})) return 1;
    if (!call_cpp<create_process>(c, {{A7, a.glow}})) return 1;
    r[A11] = r[A9];
    r[A9] = 0;
    c->z = 1;
    wr_long(c, data(c, 100), 0);  // (100 decimal, as in the original)
    wr_long(c, data(c, 0x120), rd_long(c, data(c, 0x160)));
    return slide(c, RoundSlideExit::icon_left);
}

int icon_out(gsp_t *c)
{
    auto &r = c->r;
    r[A8] = r[A11];
    if (!create(c, G::FLASH_PID, a.maybe_sparkle)) return 1;
    return die(c, a.sucide);
}

// MAKE_ICON_GLOW (process; a9 the icon): its glow animation every 10 seconds.
int glow(gsp_t *c)
{
    native::hit(p_glow);
    c->r[A8] = c->r[A9];
    return flash(c, a.icon_anim, CrowdExit::icon_glow);
}
int glow_pause(gsp_t *c) { return sleep_for(c, D::TSEC * 10, a.glow_wake); }

// MAYBE_A_SPARKLE (process; a8 the icon): an ICON_SPARKLE every 50-170 ticks.
int maybe_sparkle(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_maybe);
    draw_zero_to(c, 120);
    r[A0] = gsp_add(c, r[A0], 50, 0);
    return sleep(c, a.prcslp, r[A0], a.maybe_wake);
}
int maybe_wake(gsp_t *c)
{
    if (!create(c, G::FLASH_PID, a.icon_sparkle)) return 1;
    return maybe_sparkle(c);
}

// ICON_SPARKLE (process; a8 the icon): a sparkle at one of seven points on it.
int icon_sparkle(gsp_t *c)
{
    auto &r = c->r;
    set_result_flags(c, r[A14] = rd_word(c, a.reduce_bog));
    if (r[A14]) {
        native::hit(p_sparkle_bog);
        return die(c, a.sucide);
    }
    native::hit(p_sparkle);
    draw_zero_to(c, 6);
    r[A2] = r[A0] = gsp_add(c, gsp_sll(c, r[A0], 5), a.where_sparkle, 0);
    r[A14] = rd_word(c, r[A2]);
    r[A0] = gsp_add(c, rd_word(c, r[A8] + D::OXPOS), r[A14], 0);
    r[A14] = rd_word(c, r[A2] + 0x10);
    r[A1] = gsp_add(c, rd_word(c, r[A8] + D::OYPOS), r[A14], 0);
    r[A0] = gsp_sll(c, r[A0], 16);
    r[A1] = gsp_sll(c, r[A1], 16);
    r[A2] = a.sparkle_image;
    r[A3] = gsp_add(c, rd_long(c, r[A8] + D::OZVAL), 1, 0);
    r[A4] = kDma;
    r[A5] = G::TYPWWFICON;
    r[A6] = r[A7] = 0;
    c->z = 1;
    if (!make_object(c, a.sparkle_made, 0)) return 1;
    draw_zero_to(c, 2);
    r[A0] = gsp_add(c, gsp_sll(c, r[A0], 5), a.which_sparkle, 0);
    return flash(c, rd_long(c, r[A0]), CrowdExit::icon_sparkle);
}

// The banner's object (PERFECT, DOUBLE) at [200,y], with its z and type.
bool banner_object(gsp_t *c, uint32_t y, uint32_t image, uint32_t back)
{
    auto &r = c->r;
    r[A0] = pos(200);
    r[A1] = pos(y);
    r[A2] = image;
    r[A3] = 0x1799;
    r[A4] = kDma;
    r[A5] = G::TYPPERFECT;
    r[A6] = r[A7] = 0;
    c->z = 1;
    return make_object(c, back, 0);
}

// CREATE_PERFECT (process; a10 the winner): PERFECT rises with its dissolving copy to y 100 (DOUBLE above it the
// second time the side wins without a scratch), flashes, glints run down it; then as the time out's banner.
int perfect(gsp_t *c)
{
    auto &r = c->r;
    if (exists(c, G::CYCPID, 0xFFFFFFFFu) != 0) {
        native::hit(p_perfect_none);
        return die(c, a.sucide);
    }
    native::hit(p_perfect);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xC4}})) return 1;
    if (!banner_object(c, 300, a.perfect, a.perfect_made)) return 1;
    r[A0] = gsp_sub(c, 0, 0x00040000u, 0);  // MOVI YSPEED / NEG
    wr_long(c, r[A8] + D::OYVEL, r[A0]);
    const auto winner = r[A10];
    if (translated_modules()) push_local(c, winner);
    r[A9] = a.perfect_dissolve;
    r[A11] = 12;
    r[A10] = a.perfect;
    if (!create(c, G::FX_PID, a.copy_up)) return 1;
    r[A10] = translated_modules() ? pull_local(c) : winner;
    set_result_flags(c, r[A10]);
    return sleep(c, a.prcslp, 1, a.perfect_wake);
}

int perfect_rising(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, r[A8] + D::OYPOS);
    gsp_sub(c, r[A0], 100, 0);
    if (static_cast<int32_t>(r[A0]) >= 100) {
        native::hit(p_perfect_rise);
        return sleep(c, a.prcslp, 1, a.perfect_wake);
    }
    r[A0] = 0;
    c->z = 1;
    wr_long(c, r[A8] + D::OYVEL, 0);
    r[A0] = G::FX_PID;
    r[A1] = 0;
    set_result_flags(c, r[A1] = ~r[A1]);
    if (!call_cpp<remove_masked_processes>(c)) return 1;
    r[A10] = gsp_add(c, fighter_word(c, r[A10], FighterWord::roster_slot), 1, 0);
    r[A0] = rd_word(c, a.perfect_wins) & r[A10];
    set_result_flags(c, r[A0]);
    if (r[A0] != 0) {
        native::hit(p_double);
        if (!create(c, G::ADD_INIT_PID, a.create_double)) return 1;
    }
    r[A0] = rd_word(c, a.perfect_wins) | r[A10];
    c->z = r[A0] == 0;
    wr_word(c, a.perfect_wins, r[A0]);
    return flash(c, a.perfect_flash, CrowdExit::perfect);
}

// MOVI count,A9 / JRUC LOOK_FOR_IT (lifebar_messages.cpp).
int look_for_it(gsp_t *c, uint32_t count)
{
    set_result_flags(c, c->r[A9] = count);
    return look_for_next_round(c);
}

int perfect_flashed(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xA8}})) return 1;
    r[A10] = a.perfect_glints;
    const auto object = r[A8];
    set_stack_pointer(c, stack_pointer(c) - 32);  // PUSH A8
    r[A9] = rd_word(c, r[A8] + D::OXPOS);
    r[A8] = (rd_long(c, r[A8] + D::OYVAL) & 0xFFFF0000u) | (r[A9] & 0xFFFFu);  // MOVX A9,A8
    r[A9] = 2;
    const bool ok = create(c, G::FLASH_PID, a.sprinkle);
    set_stack_pointer(c, stack_pointer(c) + 32);
    r[A8] = object;
    if (!ok) return 1;
    return look_for_it(c, 110);
}

// CREATE_DOUBLE (process): DOUBLE over PERFECT, its flash, then as the time out's banner.
int create_double(gsp_t *c)
{
    native::hit(p_double_plate);
    if (!banner_object(c, 80, a.doubled, a.double_made)) return 1;
    return flash(c, a.double_flash, CrowdExit::double_bonus);
}

// COPY_OBJ_AND_MOVE_UP (process; a8 the banner, a9 the dissolve animation, a10 the image): every 3 ticks a copy at
// the banner's place, which KILL_THEM_EVENTUALLY_EACH moves back and dissolves.
int copy_banner(gsp_t *c, uint32_t image)
{
    auto &r = c->r;
    native::hit(p_copy);
    r[A1] = rd_long(c, r[A10] + D::OYVAL);
    r[A0] = pos(200);
    set_result_flags(c, r[A2] = image);
    r[A3] = 0x1799;
    r[A4] = kDma;
    r[A5] = G::TYPPERFECT;
    r[A6] = r[A7] = 0;
    c->z = 1;
    if (!make_object(c, a.copy_made, 0)) return 1;
    if (!create(c, G::OVRHED_PID, a.kill_each)) return 1;
    return sleep_for(c, 3, a.copy_wake);
}

int copy_again(gsp_t *c)
{
    if (translated_modules()) {
        const auto image = pull_local(c);
        push_local(c, image);
        return copy_banner(c, image);
    }
    const auto owner = Process(c).base;
    auto *slot = presentation_task(c, owner);
    if (!slot) return invalid_presentation(c);
    const auto *copy = resume_presentation<PerfectCopy>(c, owner, *slot, 1,
        [](const PresentationWords &words) -> std::optional<PerfectCopy> {
            if (words[0] < eq::sys::ROM) return std::nullopt;
            return PerfectCopy{words[0]};
        });
    return copy ? copy_banner(c, copy->image) : invalid_presentation(c);
}

int copy_up(gsp_t *c)
{
    auto &r = c->r;
    const auto image = r[A10];
    if (translated_modules()) push_local(c, image);
    else if (!reserve_presentation(c, Process(c).base, PerfectCopy{image}, 1)) return 1;
    r[A10] = r[A8];
    return copy_banner(c, image);
}

// KILL_THEM_EVENTUALLY_EACH (process; a8 the copy, a9 its dissolve animation or 0): 6 ticks moving back in z, then
// the dissolve; removed.
int step_back(gsp_t *c, uint32_t wake)
{
    auto &r = c->r;
    r[A1] = gsp_sub(c, rd_word(c, r[A8] + D::OZPOS), 1, 0);
    wr_word(c, r[A8] + D::OZPOS, r[A1]);
    return sleep_for(c, 1, wake);
}
int kill_each(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = 6;
    set_result_flags(c, r[A9]);
    if (r[A9] == 0) {
        native::hit(p_normal);
        return step_back(c, a.normal_wake);
    }
    native::hit(p_back);
    return step_back(c, a.back_wake);
}
int back_wake(gsp_t *c)
{
    auto &r = c->r;
    if (--r[A11]) return step_back(c, a.back_wake);
    r[A1] = r[A9];
    return flash(c, r[A9], CrowdExit::back_flash);
}
int normal_wake(gsp_t *c)
{
    if (--c->r[A11]) return step_back(c, a.normal_wake);
    return delete_and_die(c, a.normal_gone);
}

// RANDOM_SPARKLE (process): every 20 ticks while no sparkle is going, one of 40 points of the WrestleMania logo
// (at [102,7]) sparkles; then 30 ticks.
int random_sparkle(gsp_t *c) { return sleep_for(c, 20, a.random_wake); }
int random_wake(gsp_t *c)
{
    auto &r = c->r;
    if (exists(c, G::FLASH_PID, 0xFFFFFFFFu) != 0) {
        native::hit(p_random_busy);
        return random_sparkle(c);
    }
    native::hit(p_random);
    draw_zero_to(c, 39);
    r[A9] = r[A0];
    r[A8] = 0x00660007u;  // [102,7]
    r[A10] = a.mania_glints;
    r[A11] = gsp_add(c, gsp_sll(c, r[A9], 5), r[A10], 0);
    r[A9] = 4;
    if (!create(c, G::FLASH_PID, a.start_sparkle)) return 1;
    return sleep(c, LoopSleep{a.prclsp}, 30, a.random_sparkle);  // SLOOP 30,RANDOM_SPARKLE
}

// SPRINKLE_GLINTS (process; a8 [y,x], a9 the sparkle choice, a10 the points up to -1): a START_SPARKLE every 5 ticks.
int draw_glint(gsp_t *c, ProcessSlot *slot, uint32_t point)
{
    auto &r = c->r;
    set_result_flags(c, r[A6] = point);
    r[A11] = gsp_add(c, gsp_sll(c, r[A6], 5), r[A10], 0);
    r[A1] = gsp_add(c, rd_long(c, r[A11]), 1, 0);
    if (r[A1] == 0) {
        if (slot) finish_presentation(c, *slot, 1);
        return die(c, a.sucide);
    }
    native::hit(p_glint);
    if (!create(c, G::FLASH_PID, a.start_sparkle)) return 1;
    r[A6] = gsp_add(c, r[A6], 1, 0);
    if (slot) revise_presentation(c, Process(c).base, *slot, SparkleTrack{r[A6]});
    else push_local(c, r[A6]);
    return sleep(c, LoopSleep{a.prclsp}, 5, a.next_sparkle);  // SLOOP 5,NEXT_SPARKLE
}

int sprinkle(gsp_t *c)
{
    if (translated_modules()) return draw_glint(c, nullptr, 0);
    const auto owner = Process(c).base;
    if (!reserve_presentation(c, owner, SparkleTrack{0}, 1)) return 1;
    return draw_glint(c, presentation_task(c, owner), 0);
}

int next_glint(gsp_t *c)
{
    if (translated_modules()) return draw_glint(c, nullptr, pull_local(c));
    const auto owner = Process(c).base;
    auto *slot = presentation_task(c, owner);
    if (!slot) return invalid_presentation(c);
    const auto limit = c->r[A10] == a.perfect_glints ? 17u : 40u;
    const auto *track = resume_presentation<SparkleTrack>(c, owner, *slot, 1,
        [limit](const PresentationWords &words) -> std::optional<SparkleTrack> {
            if (!words[0] || words[0] > limit) return std::nullopt;
            return SparkleTrack{words[0]};
        });
    return track ? draw_glint(c, slot, track->point) : invalid_presentation(c);
}

// START_SPARKLE (process; a8 [y,x], a11 the point, a9 the sparkle choice): one sparkle there.
int start_sparkle(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_start);
    r[A14] = rd_word(c, r[A11]);
    r[A0] = gsp_add(c, r[A8], r[A14], 0);
    r[A1] = gsp_srl(c, r[A8], 16);
    r[A14] = rd_word(c, r[A11] + 0x10);
    r[A1] = gsp_add(c, r[A1], r[A14], 0);
    r[A0] = gsp_sll(c, r[A0], 16);
    r[A1] = gsp_sll(c, r[A1], 16);
    r[A2] = a.sparkle_image;
    r[A3] = 0x1800;
    r[A4] = kDma;
    r[A5] = r[A6] = r[A7] = 0;
    c->z = 1;
    if (!make_object(c, a.start_made, 0)) return 1;
    draw_zero_to(c, r[A9]);
    r[A0] = gsp_add(c, gsp_sll(c, r[A0], 5), a.which_sparkle, 0);
    return flash(c, rd_long(c, r[A0]), CrowdExit::start_sparkle);
}

}  // namespace

// The end of ANIM_CROWD (RETP) for these processes.
int resume_lifebar_sparkle(gsp_t *c, CrowdExit exit)
{
    switch (exit) {
    case CrowdExit::icon_glow: return glow_pause(c);
    case CrowdExit::icon_sparkle: return delete_and_die(c, a.sparkle_gone);
    case CrowdExit::perfect: return perfect_flashed(c);
    case CrowdExit::double_bonus: return look_for_it(c, 110);
    case CrowdExit::back_flash: return delete_and_die(c, a.back_gone);
    case CrowdExit::start_sparkle: return delete_and_die(c, a.start_gone);
    default: return resume_unknown_crowd_parent(c, program_counter(c));
    }
}

uint32_t legacy_round_slide_return(RoundSlideExit exit)
{
    return a.slide_returns[static_cast<unsigned>(exit)];
}

std::optional<RoundSlideExit> read_legacy_round_slide_return(uint32_t parent)
{
    if (parent) {
        for (unsigned i = 0; i < a.slide_returns.size(); ++i)
            if (a.slide_returns[i] == parent) return static_cast<RoundSlideExit>(i);
    }
    return std::nullopt;
}

int resume_end_round_slide(gsp_t *c, RoundSlideExit exit)
{
    switch (exit) {
    case RoundSlideExit::top:
    case RoundSlideExit::bottom: return die(c, a.sucide);
    case RoundSlideExit::icon_entered: return icon_in(c);
    case RoundSlideExit::icon_left: return icon_out(c);
    }
    return 1;
}

bool register_lifebar_sparkles(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    a.prcslp = s("PRCSLP");
    a.prclsp = s("PRCLSP");
    a.sucide = s("SUCIDE");
    bind_random(s);
    a.reduce_bog = s("reduce_bog");
    a.worldtly = s("WORLDTLY");
    a.zflip = s("ZFLIP_POS_VAR");
    a.p1rounds = s("p1rounds");
    a.p2rounds = s("p2rounds");
    a.perfect_wins = s("PERFECT_WINS");
    a.count_proc = s("wrestler_count_proc");
    a.count = s("wrestler_count");
    a.rounds = s("WHICH_ROUND");
    a.names = s("WHICH_WRESTLE_NAME");
    a.mvebar_r = s("MVEBAR_R");
    a.mvebar_b = s("MVEBAR_B");
    a.plate_r = s("AWDNMPL_R");
    a.plate_b = s("AWDNMPL_B");
    a.logo_r = s("DIAGLGO_R");
    a.logo_b = s("DIAGLGO_B");
    a.name_palette = s("WGSF_W_P1");
    a.icon = s("WWFICON10");
    a.icon_anim = s("WWF_ICON_ANIM");
    a.sparkle_image = s("SPRKLA01");
    a.where_sparkle = s("WHERE_SPARKLE");
    a.which_sparkle = s("WHICH_SPARKLE");
    a.perfect = s("PERFCT09");
    a.perfect_dissolve = s("PERFECT_DISSOLVE_ANIM");
    a.perfect_flash = s("PERFECT_FLASH_ANIM");
    a.doubled = s("DOUBLE09");
    a.double_flash = s("DOUBLE_FLASH_ANIM");
    a.perfect_glints = s("WHERE_PERFECT_SPARKLE");
    a.mania_glints = s("WHERE_WRESTLMANIA_SPARKLES");
    a.glow = s("MAKE_ICON_GLOW");
    a.maybe_sparkle = s("MAYBE_A_SPARKLE");
    a.icon_sparkle = s("ICON_SPARKLE");
    a.copy_up = s("COPY_OBJ_AND_MOVE_UP");
    a.kill_each = s("KILL_THEM_EVENTUALLY_EACH");
    a.start_sparkle = s("START_SPARKLE");
    a.sprinkle = s("SPRINKLE_GLINTS");
    a.create_double = s("CREATE_DOUBLE");
    a.random_sparkle = s("RANDOM_SPARKLE");
    a.next_sparkle = s("NEXT_SPARKLE");
    a.top_text = s("LIFEBAR::WHICH_TEXT_SET.after_beginobj");
    a.top_bar = s("LIFEBAR::WHICH_BAR_SET.after_beginobj");
    a.bot_name = s("LIFEBAR::ON_LEFT.after_beginobjp");
    a.bot_plate = s("LIFEBAR::ON_LEFT2.after_beginobj");
    a.bot_logo = s("LIFEBAR::ON_LEFT3.after_beginobj");
    a.icon_made = s("LIFEBAR::IN_FORWARD_POS.after_beginobj");
    a.bar_made = s("LIFEBAR::IN_FORWARD_POS2.after_beginobj");
    a.slide_returns = {s("LIFEBAR::WHICH_BAR_SET.after_zip_him_on"), s("LIFEBAR::ON_LEFT3.after_zip_him_on"),
                       s("LIFEBAR::IN_FORWARD_POS2.after_zip_him_on.1"), s("LIFEBAR::IN_FORWARD_POS2.after_zip_him_on.2")};
    a.sparkle_made = s("LIFEBAR::ICON_SPARKLE.after_beginobj");
    a.sparkle_gone = s("LIFEBAR::ICON_SPARKLE.after_delobja8");
    a.perfect_made = s("LIFEBAR::CREATE_PERFECT.after_beginobj");
    a.double_made = s("LIFEBAR::CREATE_DOUBLE.after_beginobj");
    a.copy_made = s("LIFEBAR::COPY_OBJ_AND_MOVE_UP2.after_beginobj");
    a.back_gone = s("LIFEBAR::MOVE_IT_BACK.after_delobja8");
    a.normal_gone = s("LIFEBAR::NORMAL_KILL.after_delobja8");
    a.start_made = s("LIFEBAR::START_SPARKLE.after_beginobj");
    a.start_gone = s("LIFEBAR::START_SPARKLE.after_delobja8");
    a.icon_wake = s("LIFEBAR::IN_FORWARD_POS2.wake");
    a.glow_wake = s("LIFEBAR::MAKE_ICON_GLOW.wake");
    a.maybe_wake = s("LIFEBAR::MAYBE_A_SPARKLE.wake");
    a.perfect_wake = s("LIFEBAR::__blk503.wait_loop.wake");
    a.copy_wake = s("LIFEBAR::COPY_OBJ_AND_MOVE_UP2.wake");
    a.back_wake = s("LIFEBAR::MOVE_IT_BACK.wake");
    a.normal_wake = s("LIFEBAR::NORMAL_KILL.wake");
    a.random_wake = s("LIFEBAR::RANDOM_SPARKLE.wake");
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("CREATE_END_ROUND_TOP"), round_top},
        {s("CREATE_END_ROUND_BOT"), round_bottom},
        {s("CREATE_END_ROUND_ICON"), round_icon},
        {a.icon_wake, icon_wait},
        {a.glow, glow},
        {a.glow_wake, glow},
        {a.maybe_sparkle, maybe_sparkle},
        {a.maybe_wake, maybe_wake},
        {a.icon_sparkle, icon_sparkle},
        {s("CREATE_PERFECT"), perfect},
        {a.perfect_wake, perfect_rising},
        {a.create_double, create_double},
        {a.copy_up, copy_up},
        {a.copy_wake, copy_again},
        {a.kill_each, kill_each},
        {a.back_wake, back_wake},
        {a.normal_wake, normal_wake},
        {a.random_sparkle, random_sparkle},
        {a.random_wake, random_wake},
        {a.sprinkle, sprinkle},
        {a.next_sparkle, next_glint},
        {a.start_sparkle, start_sparkle},
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!register_native_entry(address, fn, "end of round")) {
            error = "cannot register the end-of-round plates and sparkles";
            return false;
        }
    return true;
}
}  // namespace wwf::game

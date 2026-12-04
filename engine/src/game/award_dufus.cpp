// AWARD.ASM: the skill bonus icons under a player's meter and on the progress screen, and the "dufus" boxes - the
// hints (run, get up, out of the ring) that zoom in for a human player who seems not to know them.
#include "game/integer_math.h"
#include "game/award_icons.h"
#include "game/mproc.h"
#include "game/held_controls.h"
#include "game/lifebar.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "game/text_render.h"
#include "xlat/eq.h"

#include <string>
#include <utility>

namespace wwf::game {
bool resume_round_end(gsp_t *c, uint32_t parent);  // lifebar_round_end.cpp
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace M = eq::mproc;
namespace P = eq::plyr;
namespace S = eq::sys;
constexpr uint32_t pos(int32_t whole) { return static_cast<uint32_t>(whole) << 16; }
constexpr int32_t kBoxY = 144 + 23, kBoxRight = 399 - (59 + 40), kBoxLeft = 40 + 59;  // DUFUS_BOX_*

struct {
    uint32_t prcslp, sucide, active, pstatus, finishing, ok_to_die, boxes_on;
    uint32_t bicons[2], streaks[2], totals[2], progress, width, skill, flags[2], objects[2], messages, box,
        palettes[2];
    uint32_t audit_icons, display, flash;
    uint32_t bonus_made, icon_made, bonus_deleted, progress_made, progress_deleted, text_made, box_made,
        box_deleted[2], after_retp;
    uint32_t finish_wake, created_wake, min_wake, wait_wake, zoom_wake, flash_wake[2], done_wake;
} a;

native::Probe p_bonus("show_bonus_icons"), p_bonus_reset("show_bonus_icons: no win streak: total reset"),
    p_bonus_none("show_bonus_icons: no icons"), p_progress("show_progress_bicons"),
    p_progress_none("show_progress_bicons: none"), p_dufus("show_dufus_messages"),
    p_finishing("show_dufus_messages: a finishing move"), p_on("dufus_msg_on: shown"),
    p_on_off("dufus_msg_on: off for him"), p_on_abort("dufus_msg_on: a button"),
    p_box("display_dufus_message: a box"), p_box_none("display_dufus_message: not shown"),
    p_box_flash("display_dufus_message: full size");

int sleep_ticks(gsp_t *c, uint32_t ticks, uint32_t wake) { return sleep(c, a.prcslp, ticks, wake); }  // SLEEPK

bool zero(gsp_t *c, uint32_t value)
{
    set_result_flags(c, value);
    return c->z;
}

// CALLA BEGINOBJ(P) / DELOBJ with the original's return on the stack (they log their caller).
bool made(gsp_t *c, uint32_t back, bool palette = false)
{
    gsp_push(c, back);
    const bool ok = palette ? begin_palette_object(c) : begin_object(c);
    gsp_pop(c);
    return ok;
}
bool deleted(gsp_t *c, uint32_t back)
{
    gsp_push(c, back);
    const bool ok = delete_object(c, c->r[A0]);
    gsp_pop(c);
    return ok;
}

// MMTM and MMFM always use 32-bit slots. The two-register PUSH macro
// instead uses field 1 and sets the result flags when restoring each register.
enum class RegisterSave { multiple, field };

template<Reg... Registers>
struct Saved {
    static constexpr Reg regs[] = {Registers...};
    gsp_t *c;
    RegisterSave mode;

    explicit Saved(gsp_t *cpu, RegisterSave kind = RegisterSave::multiple) : c(cpu), mode(kind)
    {
        for (auto reg : regs) {
            if (mode == RegisterSave::field) save_register(c, c->r[reg]);
            else gsp_push(c, c->r[reg]);
        }
    }
    ~Saved()
    {
        if (c->stop) return;
        for (unsigned i = sizeof...(Registers); i > 0; --i)
            c->r[regs[i - 1]] = mode == RegisterSave::field ? restore_register(c) : gsp_pop(c);
    }
};

// The icons in a row from x a0 (an image's width apart), each object stored at *a9+; a 0 after them.
bool icon_row(gsp_t *c, uint32_t y, uint32_t back, int width_reg)
{
    auto &r = c->r;
    do {
        r[A1] = pos(y);
        const auto a0 = r[A0];
        r[SP] -= 32;  // PUSH A0
        const bool ok = made(c, back);
        r[SP] += 32;
        if (!ok) return false;
        r[A0] = a0;
        r[width_reg] = gsp_sll(c, rd_word(c, r[A2]), 16);
        r[A0] = gsp_add(c, r[A0], r[width_reg], 0);
        wr_long(c, r[A9], r[A8]);
        r[A9] += 32;
    } while (!zero(c, r[A2] = rd_long(c, r[A9])));
    return true;
}

// show_bonus_icons (a10 the player): "skill bonus" and his icon total in icons - none without a win streak (the
// total is reset then).
bool bonus_icons(gsp_t *c)
{
    auto &r = c->r;
    const Saved<A0, A1, A2, A3, A4, A5, A6, A7, A9, A11> keep(c);
    const unsigned p = !zero(c, r[A10]);
    r[A0] = pos(81);
    r[A9] = a.bicons[p];
    if (zero(c, r[A1] = rd_word(c, a.streaks[p]))) {
        native::hit(p_bonus_reset);
        r[A0] = 0;
        c->z = 1;
        wr_long(c, a.totals[p], 0);
    } else if (zero(c, r[A1] = rd_long(c, a.totals[p])))
        native::hit(p_bonus_none);
    else {
        native::hit(p_bonus);
        if (!call(c, a.audit_icons)) return false;  // TODO(6.3): cut, cabinet audit (AUD_PnICONMAX)
        if (p) r[A0] = pos(321);
        if (!call_cpp<prepare_icon_strip>(c)) return false;
        r[A1] = pos(198);
        r[A2] = a.skill;
        r[A3] = 104 + 200;
        r[A4] = S::DMAWNZ | D::M_SCRNREL;
        r[A5] = G::CLSNEUT;
        r[A6] = r[A7] = 0;
        c->z = 1;
        if (!made(c, a.bonus_made)) return false;
        wr_long(c, r[A9], r[A8]);
        r[A9] += 32;
        r[A0] = zero(c, r[A10]) ? pos(81) : pos(321);
        r[A1] = gsp_sll(c, rd_long(c, a.width), 16);
        r[A0] = gsp_sub(c, r[A0], r[A1], 0);
        r[A2] = rd_long(c, r[A9]);
        if (!icon_row(c, 198 + 22, a.icon_made, A11)) return false;
    }
    r[A0] = 0;
    c->z = 1;
    wr_long(c, r[A9], 0);
    return true;
}

// The objects listed from a2 deleted (DELOBJ), up to a 0.
bool delete_list(gsp_t *c, uint32_t back)
{
    auto &r = c->r;
    for (;;) {
        r[A0] = rd_long(c, r[A2]);
        r[A2] += 32;
        if (zero(c, r[A0])) return true;
        if (!deleted(c, back)) return false;
    }
}

// show_progress_bicons: the icon total (player 2's, else player 1's) on the progress screen.
bool progress_icons(gsp_t *c)
{
    auto &r = c->r;
    const Saved<A0, A1, A2, A3, A4, A5, A6, A6, A9, A10> keep(c);
    if (zero(c, r[A1] = rd_long(c, a.totals[1])) && zero(c, r[A1] = rd_long(c, a.totals[0]))) {
        native::hit(p_progress_none);
    } else {
        native::hit(p_progress);
        r[A9] = a.progress;
        if (!call_cpp<prepare_icon_strip>(c)) return false;
        r[A1] = gsp_sll(c, rd_long(c, a.width), 16);
        r[A0] = gsp_sub(c, pos(56), r[A1], 0);
        r[A2] = rd_long(c, r[A9]);
        r[A3] = 0x2000;
        r[A4] = S::DMAWNZ | D::M_SCRNREL;
        r[A5] = G::CLSNEUT;
        r[A6] = r[A7] = 0;
        r[A9] += 32;
        r[A2] = rd_long(c, r[A9]);
        if (!icon_row(c, 93, a.progress_made, A10)) return false;
    }
    r[A6] = 0;
    c->z = 1;
    gsp_st(c, r[A9], 1, 0);
    return true;
}

bool delete_progress_icons(gsp_t *c)
{
    auto &r = c->r;
    const Saved<A0, A2> keep(c, RegisterSave::field);
    r[A2] = gsp_add(c, a.progress, 32, 0);
    return delete_list(c, a.progress_deleted);
}

// suspend_all: every process but the unsuspendable ones (PROCID 0C000h) sleeps a tick longer.
void suspend_all(gsp_t *c)
{
    auto &r = c->r;
    r[A3] = a.active;
    while (!zero(c, r[A3] = rd_long(c, r[A3]))) {
        r[A14] = rd_word(c, r[A3] + M::PROCID) & 0xC000u;
        if (!zero(c, r[A14])) continue;
        r[A14] = gsp_add(c, rd_word(c, r[A3] + M::PTIME), 1, 0);
        wr_word(c, r[A3] + M::PTIME, r[A14]);
    }
}

// show_dufus_messages (JSRP'd between rounds): both players' next box (message 1), after any finishing move.
int dufus_wait_finish(gsp_t *c)
{
    auto &r = c->r;
    if (!zero(c, r[A14] = rd_word(c, a.finishing))) {
        native::hit(p_finishing);
        return sleep_ticks(c, 10, a.finish_wake);
    }
    r[A10] = 1;
    if (!create(c, G::AWARD_PID, a.display)) return 1;
    r[A10] = 1;
    r[A9] = 1;
    if (!create(c, G::AWARD_PID, a.display)) return 1;
    return sleep_ticks(c, 15, a.created_wake);
}

int show_dufus(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_dufus);
    for (int reg : {A9, A10}) {
        r[A12] -= c->fs[1];
        gsp_st(c, r[A12], 1, r[reg]);
    }
    r[A9] = 0;
    c->z = 1;
    wr_long(c, a.ok_to_die, 0);
    wr_long(c, a.boxes_on, 0);
    return dufus_wait_finish(c);
}

// PULLP a9,a10 / RETP.
int dufus_shown(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A10, A9}) {
        r[reg] = gsp_ld(c, r[A12], 1);
        r[A12] += c->fs[1];
    }
    const auto parent = rd_long(c, r[A12]);
    r[A12] += 32;
    r[A7] = a.after_retp;
    if (resume_round_end(c, parent)) return 1;
    c->pc = parent;
    return 1;
}

// dufus_msg_on (process; a9 the message, a10 the wrestler): his box, if he is human, has not won 3 in a row and has
// the message on; everything else held still 1 to 3 seconds (a button ends it after the first).
int dufus_on(gsp_t *c)
{
    auto &r = c->r;
    r[A8] = rd_word(c, r[A10] + P::PLYRNUM);
    gsp_sub(c, r[A8], 2, 0);
    if (!(c->n ^ c->v)) return die(c, a.sucide);
    r[A14] = rd_long(c, a.flags[0]);
    r[A11] = a.streaks[0];
    r[A8] = gsp_rd(c, r[A10] + P::PLYRNUM, 8);
    r[A8] = (r[A8] & 0x80) ? (r[A8] | 0xFFFFFF00u) : r[A8];  // MOVB: sign extended
    if (!zero(c, r[A8])) {
        r[A14] = rd_long(c, a.flags[1]);
        r[A11] = a.streaks[1];
    }
    r[A11] = rd_word(c, r[A11]);
    gsp_sub(c, r[A11], 3, 0);
    if (!(c->n ^ c->v)) return die(c, a.sucide);
    r[A10] = r[A9];
    r[A9] = r[A8];
    r[A11] = gsp_sub(c, r[A10], 1, 0);
    r[A8] = gsp_sll(c, 1, r[A11] & 31);
    r[A14] &= r[A8];
    if (zero(c, r[A14])) {
        native::hit(p_on_off);
        return die(c, a.sucide);
    }
    native::hit(p_on);
    r[A8] = 0;
    c->z = 1;
    wr_long(c, a.ok_to_die, 0);
    if (!create(c, 0x4000 | G::AWARD_PID, a.display)) return 1;
    set_result_flags(c, r[A10] = D::TSEC);
    return sleep_ticks(c, 1, a.min_wake);
}

int dufus_min(gsp_t *c)
{
    auto &r = c->r;
    {
        const Frame f(c);
        suspend_all(c);
    }
    if (--r[A10]) return sleep_ticks(c, 1, a.min_wake);
    set_result_flags(c, r[A10] = D::TSEC * 2);
    return sleep_ticks(c, 1, a.wait_wake);
}

int dufus_more(gsp_t *c)
{
    auto &r = c->r;
    {
        const Frame f(c);
        suspend_all(c);
    }
    poll_held_controls(c, HeldControls::active_buttons);
    if (!c->z) native::hit(p_on_abort);
    else if (--r[A10]) return sleep_ticks(c, 1, a.wait_wake);
    r[A9] = 1;
    wr_long(c, a.ok_to_die, 1);
    return die(c, a.sucide);
}

// #adjust_tl (a9 the player, a11 the objects, a2 the scale): text and box placed so the box ends at its corner.
void adjust_corner(gsp_t *c)
{
    auto &r = c->r;
    const Saved<A2, A7, A10> keep(c);
    r[A2] = gsp_srl(c, r[A2], 8);
    r[A2] &= ~0xFFu;
    c->z = r[A2] == 0;
    r[A14] = rd_long(c, r[A11] + 32);
    r[A3] = rd_long(c, r[A14] + D::OIMG);
    for (const bool vertical : {false, true}) {
        const auto size = rd_word(c, r[A3] + (vertical ? 16 : 0)) << 15;
        const auto scaled = unsigned_quotient(size, r[A2]).value;
        r[A10] = vertical ? kBoxY : zero(c, r[A9]) ? kBoxLeft : kBoxRight;
        r[A10] = gsp_sub(c, r[A10], scaled, 0);
        const auto field = vertical ? D::OYPOS : D::OXPOS;
        if (vertical) r[A14] = rd_long(c, r[A11] + 32);
        wr_word(c, r[A14] + field, r[A10]);
        r[A14] = rd_long(c, r[A11]);
        wr_word(c, r[A14] + field, r[A10]);
    }
}

// PUSHP a2,a3,a8 (MMTM A12) / #adjust_tl / SLEEPK 1.
int zoom_tick(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A8, A3, A2}) {
        r[A12] -= 32;
        wr_long(c, r[A12], r[reg]);
    }
    {
        const Frame f(c);
        adjust_corner(c);
    }
    return sleep_ticks(c, 1, a.zoom_wake);
}

// display_dufus_message (process; a9 the player, a10 the message 1-3): the message's box zooms in from small, flashes
// twice and stays until award_ok_to_die; the message is then off for him.
int display_dufus(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, a.pstatus);
    const unsigned p = !zero(c, r[A9]);
    r[A0] = rd_word(c, a.streaks[p]);
    gsp_sub(c, r[A0], p ? 3 : 4, 0);
    if (!(c->n ^ c->v)) {
        native::hit(p_box_none);
        return die(c, a.sucide);
    }
    r[A1] = a.flags[p];
    r[A0] = pos(p ? kBoxRight : kBoxLeft);
    r[A11] = a.objects[p];
    if (!((r[A14] >> (r[A9] & 31)) & 1)) {
        c->z = 1;
        native::hit(p_box_none);
        return die(c, a.sucide);
    }
    r[A2] = rd_long(c, r[A1]);
    r[A3] = 1;
    r[A10] = gsp_sub(c, r[A10], 1, 0);
    r[A8] = r[A10];
    r[A3] = gsp_sll(c, r[A3], r[A10] & 31);
    r[A10] = r[A2];
    r[A2] &= r[A3];
    if (zero(c, r[A2])) {
        native::hit(p_box_none);
        return die(c, a.sucide);
    }
    native::hit(p_box);
    r[A10] &= ~r[A3];
    c->z = r[A10] == 0;
    wr_long(c, r[A1], r[A10]);
    r[A3] = gsp_add(c, gsp_sll(c, r[A8], 5), a.messages, 0);
    r[A2] = 1;
    wr_long(c, a.boxes_on, 1);
    r[A2] = rd_long(c, r[A3]);
    r[A1] = pos(kBoxY);
    r[A3] = 0x2000;
    r[A4] = S::DMAWNZ | D::M_3D | D::M_SCRNREL;
    r[A5] = G::CLSNEUT;
    r[A6] = r[A7] = 0;
    c->z = 1;
    {
        const Saved<A0, A1> keep(c);
        if (!made(c, a.text_made)) return 1;
    }
    wr_long(c, r[A11], r[A8]);
    r[A2] = 0x05000500u;
    wr_long(c, r[A8] + D::OSCALE, r[A2]);
    r[A2] = a.box;
    r[A3] = gsp_sub(c, r[A3], 0x10, 0);
    r[B0] = a.palettes[0];
    if (!zero(c, r[A9])) r[B0] = a.palettes[1];
    if (!made(c, a.box_made, true)) return 1;
    wr_long(c, r[A11] + 32, r[A8]);
    r[A2] = 0x05000500u;
    wr_long(c, r[A8] + D::OSCALE, r[A2]);
    r[A3] = 0x02000200u;
    return zoom_tick(c);
}

int dufus_zoom(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A2, A3, A8}) {
        r[reg] = rd_long(c, r[A12]);
        r[A12] += 32;
    }
    if (!gsp_sub(c, r[A2], 0x01000100u, 0)) {
        native::hit(p_box_flash);
        if (!call_cpp<play_sound_effect>(c, {{A0, 0xAA}})) return 1;  // BOX_OUT_SOUND
        r[A8] = rd_long(c, r[A11] + 32);
        r[A9] = 0x0101;
        if (!create(c, 0x4000 | G::AWARD_PID, a.flash)) return 1;
        return sleep_ticks(c, 5, a.flash_wake[0]);
    }
    r[A2] = gsp_sub(c, r[A2], r[A3], 0);
    if (gsp_sub(c, r[A3], 0x00010001u, 0)) r[A3] = gsp_srl(c, r[A3], 1);
    r[A8] = rd_long(c, r[A11]);
    wr_long(c, r[A8] + D::OSCALE, r[A2]);
    r[A8] = rd_long(c, r[A11] + 32);
    wr_long(c, r[A8] + D::OSCALE, r[A2]);
    return zoom_tick(c);
}

int dufus_done(gsp_t *c)
{
    auto &r = c->r;
    if (zero(c, r[A0] = rd_long(c, a.ok_to_die))) return sleep_ticks(c, 1, a.done_wake);
    for (unsigned part = 0; part < 2; ++part) {
        r[A0] = rd_long(c, r[A11] + part * 32);
        if (!deleted(c, a.box_deleted[part])) return 1;
    }
    return die(c, a.sucide);
}

// show_options (process, before a match with codes entered): both players' powerup bars for 1 to 3 seconds (a
// button ends it after the first); with instant combos the combo meters start flashing.
struct {
    uint32_t show, die, instant, player_options, buffer;
    uint32_t shown_wake, wait_wake;
} o;
native::Probe p_options("show_options"), p_options_off("show_options: not asked"),
    p_options_instant("show_options: instant combos"), p_options_button("show_options: a button");

int show_options(gsp_t *c)
{
    auto &r = c->r;
    if (zero(c, r[A9] = rd_word(c, o.show))) {
        native::hit(p_options_off);
        return die(c, a.sucide);
    }
    native::hit(p_options);
    apply_match_powerups(c);
    r[A8] = 0;
    c->z = 1;
    wr_word(c, o.die, 0);
    if (!create(c, 0, o.player_options)) return 1;
    r[A8] = 1;
    if (!create(c, 0, o.player_options)) return 1;
    if (!zero(c, r[A14] = rd_word(c, o.instant))) {
        native::hit(p_options_instant);
        for (uint32_t side : {0u, 1u}) {
            r[A10] = side;
            if (!call_cpp<flash_player_meter>(c, {}, 1, side)) return 1;
        }
    }
    set_result_flags(c, D::TSEC);
    return sleep_ticks(c, D::TSEC, o.shown_wake);
}

int options_wait(gsp_t *c) { return sleep_ticks(c, 1, o.wait_wake); }

int options_shown(gsp_t *c)
{
    set_result_flags(c, c->r[A9] = D::TSEC * 2);
    return options_wait(c);
}

int options_tick(gsp_t *c)
{
    auto &r = c->r;
    poll_held_controls(c, HeldControls::active_buttons);
    if (!c->z) native::hit(p_options_button);
    else if (--r[A9]) return options_wait(c);
    r[A8] = 1;
    wr_word(c, o.die, 1);
    for (uint32_t id : {G::TYPVELALWAYS + 0x11, G::TYPVELALWAYS + 0x10}) {  // RPUBAROID, LPUBAROID
        Frame frame(c);
        delete_objects_by_id(c, id);
    }
    r[A8] = 0;
    c->z = 1;
    wr_word(c, o.show, 0);
    return die(c, a.sucide);
}

}  // namespace

// decompress_string: expand the six-bit text at A0 into a NUL-terminated byte string.
void decompress_message(gsp_t *c, uint32_t buffer)
{
    auto &r = c->r;
    const Saved<A1, A2> keep(c, RegisterSave::field);
    r[A1] = buffer;
    const auto st = gsp_get_st(c);
    for (;;) {
        r[A2] = gsp_rd(c, r[A0], 6);
        r[A0] += 6;
        if (zero(c, r[A2])) break;
        r[A2] = gsp_add(c, r[A2], 0x1F, 0);
        gsp_wr(c, r[A1], 8, r[A2]);
        r[A1] = gsp_add(c, r[A1], 8, 0);
    }
    gsp_set_st(c, st);
    r[A0] = 0;
    c->z = 1;
    gsp_wr(c, r[A1], 8, 0);
}

namespace {
bool decompress(gsp_t *c)
{
    decompress_message(c, o.buffer);
    return true;
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
}  // namespace

// JSRP show_dufus_messages from the rewritten announce_rnd_winner (its return already on A12).
int start_dufus_messages(gsp_t *c) { return show_dufus(c); }

bool remove_progress_icons(gsp_t *c) { return delete_progress_icons(c); }
bool draw_progress_icons(gsp_t *c) { return progress_icons(c); }

bool delete_bonus_icons(gsp_t *c)
{
    auto &r = c->r;
    const Saved<A0, A2> keep(c, RegisterSave::field);
    r[A2] = a.bicons[!zero(c, r[A10])];
    return delete_list(c, a.bonus_deleted);
}

bool draw_bonus_icons(gsp_t *c) { return bonus_icons(c); }

void bind_bonus_icons(const Symbols &s)
{
    a.bicons[0] = s("p1bicon");
    a.bicons[1] = s("p2bicon");
    a.streaks[0] = s("p1winstreak");
    a.streaks[1] = s("p2winstreak");
    a.totals[0] = s("p1icon_total");
    a.totals[1] = s("p2icon_total");
    a.progress = s("progress_icons");
    a.progress_deleted = s("AWARD::__blk325#del_picon.after_delobj");
    a.progress_made = s("AWARD::__blk325#dopicon_loop.after_beginobj");
    a.width = s("icon_string_width");
    a.skill = s("SKILBON");
    a.audit_icons = s("audit_icons");
    a.bonus_made = s("AWARD::__blk325#do_bonus.after_beginobj");
    a.icon_made = s("AWARD::__blk325#dobicon_loop.after_beginobj");
    a.bonus_deleted = s("AWARD::__blk325#del_bicon.after_delobj");
}

bool register_award_dufus(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_bonus_icons(s);
    bind_combo_counter(s);
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.active = s("ACTIVE");
    a.pstatus = s("PSTATUS");
    a.finishing = s("in_finish_move");
    a.ok_to_die = s("award_ok_to_die");
    a.boxes_on = s("dboxes_on");
    a.flags[0] = s("p1dufus_msg_flags");
    a.flags[1] = s("p2dufus_msg_flags");
    a.objects[0] = s("p1dufus_obj");
    a.objects[1] = s("p2dufus_obj");
    a.messages = s("dufus_msgs");
    a.box = s("INFOBOX");
    a.palettes[0] = s("DPLT_B_P");
    a.palettes[1] = s("DPLT_R_P");
    bind_held_controls(s);
    bind_award_display_data(s);
    a.display = s("display_dufus_message");
    a.flash = s("FLASHME");
    a.text_made = s("AWARD::__blk325#dufus_msg_box.after_beginobj");
    a.box_made = s("AWARD::__blk325#p1_dufus_box_pal.after_beginobjp");
    a.box_deleted[0] = s("AWARD::__blk325#dufus_done.after_delobj.1");
    a.box_deleted[1] = s("AWARD::__blk325#dufus_done.after_delobj.2");
    a.after_retp = s("dufus_msgs");
    a.finish_wake = s("AWARD::f_wait.wake");
    a.created_wake = s("AWARD::f_done.wake");
    a.min_wake = s("AWARD::__blk325.min_time_loop.wake");
    a.wait_wake = s("AWARD::__blk325.wait_die_loop.wake");
    a.zoom_wake = s("AWARD::__blk325.dufus_wait.wake");
    a.flash_wake[0] = s("AWARD::__blk325.dufus_flash.wake1");
    a.flash_wake[1] = s("AWARD::__blk325.dufus_flash.wake2");
    a.done_wake = s("AWARD::__blk325.dufus_done.wake");
    o = {s("do_show_options"), s("show_options_die"), s("instant_combos_on"), s("show_player_options"),
         s("message_buffer"),
         s("AWARD::__blk510.no.wake"), s("AWARD::__blk510.show_opt_wait.wake")};
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("show_options"), show_options},
        {o.shown_wake, options_shown},
        {o.wait_wake, options_tick},
        {s("decompress_string"), entry<decompress>},
        {s("show_bonus_icons"), entry<bonus_icons>},
        {s("del_bonus_icons"), entry<delete_bonus_icons>},
        {s("show_progress_bicons"), entry<progress_icons>},
        {s("del_progress_icon"), entry<delete_progress_icons>},
        {s("suspend_all"), [](gsp_t *c) { suspend_all(c); return returns(c); }},
        {s("show_dufus_messages"), show_dufus},
        {a.finish_wake, dufus_wait_finish},
        {a.created_wake, dufus_shown},
        {s("dufus_msg_on"), dufus_on},
        {a.min_wake, dufus_min},
        {a.wait_wake, dufus_more},
        {a.display, display_dufus},
        {a.zoom_wake, dufus_zoom},
        {a.flash_wake[0],
         [](gsp_t *c) {
             if (!create(c, 0x4000 | G::AWARD_PID, a.flash)) return 1;
             return sleep_ticks(c, 5, a.flash_wake[1]);
         }},
        {a.flash_wake[1], [](gsp_t *c) { return sleep_ticks(c, 1, a.done_wake); }},
        {a.done_wake, dufus_done},
    };
    for (const auto &[address, fn] : entries)
        if (!gsp_native_register_entry(address, fn, "dufus messages")) {
            error = "cannot register the bonus icons and dufus messages";
            return false;
        }
    return true;
}
}  // namespace wwf::game

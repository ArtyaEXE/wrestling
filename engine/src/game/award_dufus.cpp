// AWARD.ASM: the skill bonus icons under a player's meter and on the progress screen, and the "dufus" boxes - the
// hints (run, get up, out of the ring) that zoom in for a human player who seems not to know them.
#include "game/integer_math.h"
#include "game/award_icons.h"
#include "game/cmos.h"
#include "game/mproc.h"
#include "game/processor_state.h"
#include "game/process_pool.h"
#include "game/held_controls.h"
#include "game/lifebar.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "game/text_render.h"
#include "xlat/eq.h"

#include <string>
#include <utility>
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
bool resume_round_end(gsp_t *c, uint32_t parent);  // lifebar_round_end.cpp
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sys;
constexpr uint32_t pos(int32_t whole) { return static_cast<uint32_t>(whole) << 16; }
constexpr int32_t kBoxY = 144 + 23, kBoxRight = 399 - (59 + 40), kBoxLeft = 40 + 59;  // DUFUS_BOX_*

struct {
    uint32_t prcslp, sucide, active, pstatus, finishing, ok_to_die, boxes_on;
    uint32_t bicons[2], streaks[2], totals[2], progress, width, skill, flags[2], objects[2], messages, box,
        palettes[2];
    uint32_t bad_audit, display, flash;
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

bool zero(gsp_t *c, uint32_t value)
{
    set_result_flags(c, value);
    return value == 0;
}

// CALLA BEGINOBJ(P) / DELOBJ with the original's return on the stack (they log their caller).
bool made(gsp_t *c, uint32_t back)
{
    push_word(c, back);
    const bool ok = begin_object(c);
    pop_word(c);
    return ok;
}
bool deleted(gsp_t *c, uint32_t back)
{
    push_word(c, back);
    const bool ok = delete_object(c, c->r[A0]);
    pop_word(c);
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
            else push_word(c, c->r[reg]);
        }
    }
    ~Saved()
    {
        if (c->stop) return;
        for (unsigned i = sizeof...(Registers); i > 0; --i)
            c->r[regs[i - 1]] = mode == RegisterSave::field ? restore_register(c) : pop_word(c);
    }
};

// The icons in a row from x a0 (an image's width apart), each object stored at *a9+; a 0 after them.
bool icon_row(gsp_t *c, uint32_t y, uint32_t back, int width_reg)
{
    auto &r = c->r;
    do {
        r[A1] = pos(y);
        const auto a0 = r[A0];
        set_stack_pointer(c, stack_pointer(c) - 32);  // PUSH A0
        const bool ok = made(c, back);
        set_stack_pointer(c, stack_pointer(c) + 32);
        if (!ok) return false;
        r[A0] = a0;
        r[width_reg] = gsp_sll(c, rd_word(c, r[A2]), 16);
        r[A0] = gsp_add(c, r[A0], r[width_reg], 0);
        wr_long(c, r[A9], r[A8]);
        r[A9] += 32;
    } while (!zero(c, r[A2] = rd_long(c, r[A9])));
    return true;
}

void record_bonus_icon_maximum(gsp_t *c, unsigned player, uint32_t total)
{
    const auto id = player ? eq::audit::AUD_P2ICONMAX : eq::audit::AUD_P1ICONMAX;
    const auto previous = read_game_counter(c, id, a.bad_audit);
    gsp_sub(c, total, previous, 0);
    if (static_cast<int32_t>(total) <= static_cast<int32_t>(previous)) return;
    const auto icon_position = c->r[A0];
    store_game_counter(c, id, total, rd_word(c, a.bad_audit));
    c->r[A0] = icon_position;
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
        record_bonus_icon_maximum(c, p, r[A1]);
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
    store_field(c, r[A9], 1, 0);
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
    while (!zero(c, r[A3] = next_process_slot(c, r[A3]))) {
        r[A14] = read_process_id(c, r[A3]) & 0xC000u;
        if (!zero(c, r[A14])) continue;
        r[A14] = gsp_add(c, process_ticks(c, r[A3]), 1, 0);
        set_process_ticks(c, r[A3], r[A14]);
    }
}

void postpone_game_tasks(gsp_t *c)
{
    for (auto slot = next_process_slot(c, a.active); slot; slot = next_process_slot(c, slot)) {
        if (read_process_id(c, slot) & 0xc000u) continue;
        set_process_ticks(c, slot, process_ticks(c, slot) + 1);
    }
}

bool launch_hint(gsp_t *c, uint32_t owner, uint32_t id, uint32_t entry, const ProcessLocals &locals)
{
    return spawn_process(c, owner, id, entry, locals) ||
           create_child_with_diagnostics(c, owner, id, entry, locals, 0);
}

int dufus_wait_finish(gsp_t *c, ProcessTask task)
{
    if (rd_word(c, a.finishing)) {
        native::hit(p_finishing);
        return sleep_task(c, a.prcslp, 10, a.finish_wake, task.locals);
    }
    task.locals.a10 = 1;
    if (!launch_hint(c, task.slot, G::AWARD_PID, a.display, task.locals)) return 1;
    task.locals.a9 = 1;
    if (!launch_hint(c, task.slot, G::AWARD_PID, a.display, task.locals)) return 1;
    return sleep_task(c, a.prcslp, 15, a.created_wake, task.locals);
}

int show_dufus(gsp_t *c, ProcessTask task, unsigned reserve)
{
    native::hit(p_dufus);
    if (translated_modules()) {
        save_process_word(c, task.locals.a9);
        save_process_word(c, task.locals.a10);
    } else if (!reserve_presentation(c, task.slot, RoundHint{task.locals.a9, task.locals.a10}, reserve)) {
        return 1;
    }
    task.locals.a9 = 0;
    wr_long(c, a.ok_to_die, 0);
    wr_long(c, a.boxes_on, 0);
    return dufus_wait_finish(c, task);
}

int show_saved_dufus(gsp_t *c)
{
    const auto task = read_process_task(c);
    if (!translated_modules()) {
        const auto words = read_presentation_words(c, task.slot, 1);
        if (!words || (*words)[0] != legacy_round_hint_return()) return invalid_presentation(c);
    }
    return show_dufus(c, task, 2);
}

RoundHint *pending_hint(gsp_t *c, uint32_t owner, ProcessSlot &slot)
{
    if (auto *hint = slot.presentation_if<RoundHint>()) return hint;
    if (slot.presentation) return nullptr;
    const auto words = read_presentation_words(c, owner, 3);
    if (!words || (*words)[2] != legacy_round_hint_return()) return nullptr;
    restore_presentation(slot, RoundHint{(*words)[1], (*words)[0]});
    return slot.presentation_if<RoundHint>();
}

int resume_dufus_wait(gsp_t *c)
{
    const auto task = read_process_task(c);
    if (!translated_modules()) {
        auto *slot = presentation_task(c, task.slot);
        if (!slot || !pending_hint(c, task.slot, *slot)) return invalid_presentation(c);
    }
    return dufus_wait_finish(c, task);
}

int dufus_shown(gsp_t *c)
{
    auto [owner, saved] = read_process_task(c);
    if (!translated_modules()) {
        auto *slot = presentation_task(c, owner);
        if (!slot) return invalid_presentation(c);
        const auto *hint = pending_hint(c, owner, *slot);
        if (!hint) return invalid_presentation(c);
        saved.a9 = hint->saved_a9;
        saved.a10 = hint->winner;
        publish_process_locals(c, saved);
        finish_presentation(c, *slot, 3);
        return resume_after_round_hint(c);
    }
    saved.a10 = restore_process_word(c);
    saved.a9 = restore_process_word(c);
    publish_process_locals(c, saved);
    const auto continuation = restore_process_word(c);
    if (resume_round_end(c, continuation)) return 1;
    return resume_original_process(c, continuation, a.after_retp);
}

int dufus_on(gsp_t *c)
{
    auto [owner, saved] = read_process_task(c);
    const auto player_number = saved.a10 + P::PLYRNUM;
    if (static_cast<int16_t>(read_raw(c, player_number, 16)) >= 2) return die(c, a.sucide);
    const auto player = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(read_raw(c, player_number, 8))));
    const bool right = player != 0;
    if (static_cast<int16_t>(rd_word(c, a.streaks[right])) >= 3) return die(c, a.sucide);
    const auto message = saved.a9, index = message - 1;
    if (!(rd_long(c, a.flags[right]) & (1u << (index & 31)))) {
        native::hit(p_on_off);
        return die(c, a.sucide);
    }
    native::hit(p_on);
    wr_long(c, a.ok_to_die, 0);
    const ProcessLocals display{0, player, message, index};
    if (!launch_hint(c, owner, 0x4000 | G::AWARD_PID, a.display, display)) return 1;
    return sleep_task(c, a.prcslp, 1, a.min_wake, {0, player, D::TSEC, index});
}

int dufus_min(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    postpone_game_tasks(c);
    if (--saved.a10) return sleep_task(c, a.prcslp, 1, a.min_wake, saved);
    saved.a10 = D::TSEC * 2;
    return sleep_task(c, a.prcslp, 1, a.wait_wake, saved);
}

int dufus_more(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    postpone_game_tasks(c);
    if (poll_held_controls(c, HeldControls::active_buttons)) native::hit(p_on_abort);
    else if (--saved.a10) return sleep_task(c, a.prcslp, 1, a.wait_wake, saved);
    wr_long(c, a.ok_to_die, 1);
    return die(c, a.sucide);
}

void adjust_corner(gsp_t *c, uint32_t side, uint32_t list, uint32_t scale)
{
    const auto text = rd_long(c, list), box = rd_long(c, list + 32);
    const auto image = rd_long(c, box + D::OIMG);
    const auto divisor = (scale >> 8) & ~0xffu;
    const auto width = unsigned_quotient(rd_word(c, image) << 15, divisor).value;
    const auto height = unsigned_quotient(rd_word(c, image + 16) << 15, divisor).value;
    const auto x = (side ? kBoxRight : kBoxLeft) - width;
    const auto y = kBoxY - height;
    for (auto sprite : {box, text}) {
        wr_word(c, sprite + D::OXPOS, x);
        wr_word(c, sprite + D::OYPOS, y);
    }
}

int zoom_tick(gsp_t *c, const ProcessLocals &saved, const HintBoxZoom &zoom)
{
    if (translated_modules()) {
        save_process_word(c, zoom.scale);
        save_process_word(c, zoom.step);
        save_process_word(c, zoom.box);
    }
    adjust_corner(c, saved.a9, saved.a11, zoom.scale);
    return sleep_task(c, a.prcslp, 1, a.zoom_wake, saved);
}

int display_dufus(gsp_t *c)
{
    auto [owner, saved] = read_process_task(c);
    const bool right = saved.a9 != 0;
    const auto streak = static_cast<int16_t>(rd_word(c, a.streaks[right]));
    const auto index = saved.a10 - 1, bit = 1u << (index & 31);
    const auto hints = rd_long(c, a.flags[right]);
    if (streak >= (right ? 3 : 4) || !(rd_word(c, a.pstatus) & (1u << (saved.a9 & 31))) || !(hints & bit)) {
        native::hit(p_box_none);
        return die(c, a.sucide);
    }
    native::hit(p_box);
    saved.a10 = hints & ~bit;
    wr_long(c, a.flags[right], saved.a10);
    wr_long(c, a.boxes_on, 1);
    saved.a11 = a.objects[right];

    const auto image = rd_long(c, a.messages + 32 * index);
    const auto x = pos(right ? kBoxRight : kBoxLeft), y = pos(kBoxY);
    constexpr auto flags = S::DMAWNZ | D::M_3D | D::M_SCRNREL;
    constexpr uint32_t scale = 0x05000500u;
    const auto text = create_foreground_sprite(c, owner, {image, flags, G::CLSNEUT, x, y, 0x2000, 0, 0},
                                               a.text_made, 3);
    if (!text) return 1;
    wr_long(c, saved.a11, *text);
    wr_long(c, *text + D::OSCALE, scale);
    const auto box = add_palette_sprite(c, owner, {a.box, flags, G::CLSNEUT, x, y, 0x1ff0, 0, 0},
                                        a.palettes[right], a.box_made);
    if (!box) return 1;
    wr_long(c, saved.a11 + 32, *box);
    wr_long(c, *box + D::OSCALE, scale);
    saved.a8 = *box;
    const HintBoxZoom zoom{*box, 0x02000200u, scale};
    if (!translated_modules() && !reserve_presentation(c, owner, zoom, 3)) return 1;
    return zoom_tick(c, saved, zoom);
}

std::optional<HintBoxZoom> read_zoom(gsp_t *c, uint32_t owner, uint32_t sprite, ProcessSlot *slot)
{
    if (slot) {
        if (const auto *zoom = slot->presentation_if<HintBoxZoom>()) return *zoom;
        if (slot->presentation) return std::nullopt;
        const auto words = read_presentation_words(c, owner, 3);
        if (!words) return std::nullopt;
        auto box = (*words)[0], scale = (*words)[2];
        const auto step = (*words)[1];
        // Older C++ snapshots stored the scale and box in the opposite order.
        if (box != sprite && scale == sprite) std::swap(box, scale);
        if (box != sprite || !step || !scale) return std::nullopt;
        const HintBoxZoom zoom{box, step, scale};
        restore_presentation(*slot, zoom);
        return zoom;
    }
    auto box = restore_process_word(c);
    const auto step = restore_process_word(c);
    auto scale = restore_process_word(c);
    if (box != sprite && scale == sprite) std::swap(box, scale);
    return HintBoxZoom{box, step, scale};
}

int dufus_zoom(gsp_t *c)
{
    auto [owner, saved] = read_process_task(c);
    auto *slot = translated_modules() ? nullptr : presentation_task(c, owner);
    if (!slot && !translated_modules()) return invalid_presentation(c);
    const auto pending = read_zoom(c, owner, saved.a8, slot);
    if (!pending) return invalid_presentation(c);
    auto zoom = *pending;
    saved.a8 = zoom.box;
    if (zoom.scale == 0x01000100u) {
        if (slot) finish_presentation(c, *slot, 3);
        native::hit(p_box_flash);
        if (!play_task_sound(c, 0xAA)) return 1; // BOX_OUT_SOUND
        saved.a8 = rd_long(c, saved.a11 + 32);
        saved.a9 = 0x0101;
        if (!launch_hint(c, owner, 0x4000 | G::AWARD_PID, a.flash, saved)) return 1;
        return sleep_task(c, a.prcslp, 5, a.flash_wake[0], saved);
    }
    zoom.scale -= zoom.step;
    if (zoom.step != 0x00010001u) zoom.step >>= 1;
    wr_long(c, rd_long(c, saved.a11) + D::OSCALE, zoom.scale);
    saved.a8 = rd_long(c, saved.a11 + 32);
    zoom.box = saved.a8;
    wr_long(c, saved.a8 + D::OSCALE, zoom.scale);
    if (slot) revise_presentation(c, owner, *slot, zoom);
    return zoom_tick(c, saved, zoom);
}

int dufus_done(gsp_t *c)
{
    const auto saved = read_process_task(c).locals;
    if (!rd_long(c, a.ok_to_die)) return sleep_task(c, a.prcslp, 1, a.done_wake, saved);
    for (unsigned part = 0; part < 2; ++part) {
        const auto sprite = rd_long(c, saved.a11 + part * 32);
        if (!remove_foreground_object(c, sprite, 1, a.box_deleted[part])) return 1;
    }
    return die(c, a.sucide);
}

uint32_t message_buffer;

}  // namespace

// decompress_string: expand the six-bit text at A0 into a NUL-terminated byte string.
void decompress_message(gsp_t *c, uint32_t buffer)
{
    auto &r = c->r;
    const Saved<A1, A2> keep(c, RegisterSave::field);
    r[A1] = buffer;
    const auto st = status(c);
    for (;;) {
        r[A2] = read_raw(c, r[A0], 6);
        r[A0] += 6;
        if (zero(c, r[A2])) break;
        r[A2] = gsp_add(c, r[A2], 0x1F, 0);
        write_raw(c, r[A1], 8, r[A2]);
        r[A1] = gsp_add(c, r[A1], 8, 0);
    }
    set_status(c, st);
    r[A0] = 0;
    c->z = 1;
    write_raw(c, r[A1], 8, 0);
}

namespace {
bool decompress(gsp_t *c)
{
    decompress_message(c, message_buffer);
    return true;
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
}  // namespace

// Between-round hint presentation resumes at the caller stored in the snapshot.
int start_dufus_messages(gsp_t *c, const ProcessTask &task)
{
    if (translated_modules()) save_process_word(c, legacy_round_hint_return());
    return show_dufus(c, task, 3);
}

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
    a.bad_audit = s("BAD_AUD");
    a.bonus_made = s("AWARD::__blk325#do_bonus.after_beginobj");
    a.icon_made = s("AWARD::__blk325#dobicon_loop.after_beginobj");
    a.bonus_deleted = s("AWARD::__blk325#del_bicon.after_delobj");
}

bool register_award_dufus(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_bonus_icons(s);
    bind_process_lists(s);
    bind_object_lists(s);
    bind_sound_effects(s);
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
    message_buffer = s("message_buffer");
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("decompress_string"), entry<decompress>},
        {s("show_bonus_icons"), entry<bonus_icons>},
        {s("del_bonus_icons"), entry<delete_bonus_icons>},
        {s("show_progress_bicons"), entry<progress_icons>},
        {s("del_progress_icon"), entry<delete_progress_icons>},
        {s("suspend_all"), [](gsp_t *c) { suspend_all(c); return returns(c); }},
        {s("show_dufus_messages"), show_saved_dufus},
        {a.finish_wake, resume_dufus_wait},
        {a.created_wake, dufus_shown},
        {s("dufus_msg_on"), dufus_on},
        {a.min_wake, dufus_min},
        {a.wait_wake, dufus_more},
        {a.display, display_dufus},
        {a.zoom_wake, dufus_zoom},
        {a.flash_wake[0],
         [](gsp_t *c) {
             const auto [owner, saved] = read_process_task(c);
             if (!launch_hint(c, owner, 0x4000 | G::AWARD_PID, a.flash, saved)) return 1;
             return sleep_task(c, a.prcslp, 5, a.flash_wake[1], saved);
         }},
        {a.flash_wake[1], [](gsp_t *c) { return sleep_task(c, a.prcslp, 1, a.done_wake, read_process_task(c).locals); }},
        {a.done_wake, dufus_done},
    };
    for (const auto &[address, fn] : entries)
        if (!register_native_entry(address, fn, "dufus messages")) {
            error = "cannot register the bonus icons and dufus messages";
            return false;
        }
    return true;
}
}  // namespace wwf::game

#include "game/button_wait.h"
#include "game/decimal.h"
#include "game/ladder_match.h"
#include "game/match_title.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "game/sound_effects.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include <algorithm>

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
constexpr auto text_id = G::CLSNEUT | G::TYPTEXT | G::SUBTXT;
constexpr auto caption_id = G::CLSNEUT | G::TYPTEXT | G::SUBMES1;
constexpr auto sprite_flags = eq::sys::DMAWNZ | D::M_SCRNREL;
constexpr unsigned round_ticks = 20;

struct {
    uint32_t sleep, die, objects, foreground, caption_palette, red_palette, create_return;
} display;
struct {
    uint32_t entry, number, plate, plate_palette, digits[4], digit_palette;
    uint32_t enter_wake, exit_wake, wait_return, delete_digit, delete_plate;
} round_title;
struct {
    uint32_t entry, start_wake, red_wake, white_wake;
} blink;
struct {
    uint32_t entry, status, halt, count, time, start_time, plate, name_plate, plate_palette;
    uint32_t word, font, digits, captions, bell, options;
    uint32_t enter_wake, exit_wake, wait_return, caption_return, kill_return;
} match;

native::Probe round_in("DO_ROUNDS: slide in"), round_out("DO_ROUNDS: slide out");
native::Probe painted("blink_font: match title text"), skipped("blink_font: unrelated object"),
              finished("blink_font: last white phase");
native::Probe attract("announce_match: attract mode"), championship("announce_match: championship caption"),
              two_digits("announce_match: tens"), three_digits("announce_match: hundreds"),
              eight("announce_match: skip rounds"), sliding("announce_match: scroll group");

std::optional<uint32_t> make_sprite(gsp_t *c, uint32_t owner, unsigned x, unsigned y, uint32_t depth,
                                    uint32_t image, uint32_t palette, uint32_t id = text_id, unsigned saved_slots = 0)
{
    const bool caption = id == caption_id;
    return add_palette_sprite(c, owner, {image, sprite_flags, id, x << 16, y << 16, depth, 0, 0},
                              palette, caption ? match.caption_return : display.create_return,
                              saved_slots + (caption ? 1 : 2));
}

uint32_t slide_delta(uint32_t target, uint32_t position)
{
    return static_cast<uint32_t>(static_cast<int32_t>((target << 16) - position) >> 3);
}

struct RoundDisplay {
    uint32_t digit, plate, remaining, inherited;
    ProcessLocals saved() const { return {digit, plate, remaining, inherited}; }
};

int slide_round(gsp_t *c, const RoundDisplay &round, bool entering)
{
    native::hit(entering ? round_in : round_out);
    const auto delta = slide_delta(entering ? 190u : 300u, rd_long(c, round.digit + D::OYVAL));
    for (auto object : {round.digit, round.plate}) {
        const auto y = object + D::OYVAL;
        wr_long(c, y, rd_long(c, y) + delta);
    }
    return sleep_task(c, display.sleep, 1, entering ? round_title.enter_wake : round_title.exit_wake, round.saved());
}

int start_round(gsp_t *c)
{
    const auto owner = Process(c).base;
    const auto plate = make_sprite(c, owner, 200, 255, 0x1800, round_title.plate, round_title.plate_palette);
    if (!plate) return 1;
    wr_word(c, *plate + D::OID, 0);
    const auto number = rd_word(c, round_title.number);
    const auto index = number >= 1 && number <= 3 ? number - 1 : 3;
    const auto digit = make_sprite(c, owner, 200, 255, 0x1801, round_title.digits[index], round_title.digit_palette,
                                   text_id, 1);
    if (!digit) return 1;
    wr_word(c, *digit + D::OID, 0);
    return slide_round(c, {*digit, *plate, round_ticks, current_process_locals(c).a11}, true);
}

int advance_round(gsp_t *c, bool entering)
{
    const auto saved = read_process_task(c).locals;
    const RoundDisplay round{saved.a8, saved.a9, saved.a10 - 1, saved.a11};
    if (round.remaining) return slide_round(c, round, entering);
    if (entering) {
        publish_process_locals(c, round.saved());
        return start_attract_button_wait(c, round_title.wait_return, round_ticks);
    }
    if (!remove_foreground_object(c, round.digit, 1, round_title.delete_digit) ||
        !remove_foreground_object(c, round.plate, 1, round_title.delete_plate)) return 1;
    return die(c, display.die);
}

uint32_t paint_caption(gsp_t *c, uint32_t palette)
{
    const auto color = load_palette_color(c, palette);
    auto cursor = display.objects;
    for (auto object = rd_long(c, cursor); object; object = rd_long(c, cursor += 32)) {
        if (rd_word(c, object + D::OID) == caption_id) {
            native::hit(painted);
            wr_word(c, object + D::OPAL, color);
        } else native::hit(skipped);
    }
    return cursor + 32;
}

int blink_caption(gsp_t *c, ProcessLocals saved, bool red)
{
    saved.a8 = 0;
    saved.a11 = paint_caption(c, red ? display.red_palette : display.caption_palette);
    return sleep_task(c, display.sleep, red ? 4 : 7, red ? blink.red_wake : blink.white_wake, saved);
}

int start_blink(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    saved.a10 = 20;
    return blink_caption(c, saved, true);
}

int next_blink(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    if (--saved.a10) return blink_caption(c, saved, true);
    native::hit(finished);
    return die(c, display.die);
}

struct NumberLayout {
    // The blink process inherits these fields in saved games.
    uint32_t tens_entry, hundreds_entry;
};

std::optional<NumberLayout> make_number(gsp_t *c, uint32_t owner, uint32_t label)
{
    const auto packed = pack_decimal(std::min(rd_word(c, match.count), 999u));
    auto digit = [&](uint32_t entry) {
        return make_sprite(c, owner, 0x252, 0x43, 0x1802, rd_long(c, entry), match.font);
    };
    const auto ones = digit(match.digits + 32 * (packed & 15));
    if (!ones) return std::nullopt;
    uint32_t tens = 0, hundreds = 0;
    NumberLayout layout{32 * ((packed >> 4) & 15), packed};
    // LIFEBAR stops at the first absent decimal place, even for match 100.
    if (layout.tens_entry) {
        native::hit(two_digits);
        layout.tens_entry += match.digits;
        const auto glyph = digit(layout.tens_entry);
        if (!glyph) return std::nullopt;
        tens = *glyph;
        layout.hundreds_entry = 32 * ((packed >> 8) & 15);
        if (layout.hundreds_entry) {
            native::hit(three_digits);
            layout.hundreds_entry += match.digits;
            const auto first = digit(layout.hundreds_entry);
            if (!first) return std::nullopt;
            hundreds = *first;
        }
    }
    const auto width = [&](uint32_t object) { return rd_word(c, object + D::OSIZEX); };
    const auto total = width(label) + 5 + width(*ones) + (tens ? width(tens) : 3) +
                       (hundreds ? width(hundreds) : 0);
    auto x = 0x252 - (total >> 1);
    wr_word(c, label + D::OXPOS, x);
    x += tens ? 5 : 8;
    auto place = [&](uint32_t glyph, uint32_t previous) {
        x += width(previous);
        wr_word(c, glyph + D::OXPOS, x);
    };
    if (hundreds) place(hundreds, label);
    if (tens) place(tens, hundreds ? hundreds : label);
    place(*ones, tens ? tens : label);
    return layout;
}

uint32_t collect_match_sprites(gsp_t *c)
{
    auto cursor = display.objects;
    for (auto object = rd_long(c, display.foreground); object; object = rd_long(c, object)) {
        const auto id = rd_word(c, object + D::OID);
        if (id != text_id && id != caption_id) continue;
        wr_long(c, cursor, object);
        cursor += 32;
    }
    return cursor;
}

int start_match_slide(gsp_t *c, ProcessLocals saved, bool entering)
{
    if (!play_task_sound(c, 0xb6)) return 1;
    saved.a10 = entering ? 32 : 22;
    return sleep_task(c, display.sleep, 1, entering ? match.enter_wake : match.exit_wake, saved);
}

std::optional<uint32_t> spawn_intro_child(gsp_t *c, uint32_t owner, uint32_t pid, uint32_t entry,
                                          const ProcessLocals &saved)
{
    if (const auto slot = spawn_process(c, owner, pid, entry, saved)) return slot;
    return create_child_with_diagnostics(c, owner, pid, entry, saved, 0);
}

int start_match(gsp_t *c)
{
    if (!call_sound_word(c, eq::sound::CROWD_CHEER_0)) return 1;
    const Process process(c);
    process.set_data_long(0, 0);
    if (!rd_word(c, match.status)) {
        native::hit(attract);
        wr_word(c, match.halt, 0);
        return die(c, display.die);
    }
    for (unsigned i = 0; i < 39; ++i) wr_long(c, display.objects + 32 * i, 0);
    const auto owner = process.base;
    if (!make_sprite(c, owner, 0x252, 0x3e, 0x1800, match.plate, match.plate_palette) ||
        !make_sprite(c, owner, 0x252, 0x3e, 0x1800, match.name_plate, match.plate_palette)) return 1;
    const auto label = make_sprite(c, owner, 574, 0x4f, 0x1801, match.word, match.font);
    if (!label) return 1;
    const auto number = make_number(c, owner, *label);
    if (!number) return 1;
    const bool final = final_ladder_match(read_ladder_position(c));
    if (final) native::hit(championship);
    const auto caption = make_sprite(c, owner, 0x253, 0x68, 0x1801, rd_long(c, match.captions + (final ? 32 : 0)),
                                     display.caption_palette, caption_id);
    if (!caption) return 1;
    const ProcessLocals saved{*caption, number->tens_entry, number->hundreds_entry, collect_match_sprites(c)};
    const auto blink_slot = spawn_intro_child(c, owner, G::CYCPID, blink.entry, saved);
    if (!blink_slot) return 1;
    process.set_data_long(0, *blink_slot);
    return start_match_slide(c, saved, true);
}

int advance_match(gsp_t *c, bool entering)
{
    auto [owner, saved] = read_process_task(c);
    native::hit(sliding);
    auto cursor = display.objects;
    const auto first = rd_long(c, cursor);
    const auto delta = slide_delta(entering ? 200u : 0xfeb0u, rd_long(c, first + D::OXVAL));
    for (auto object = first; object; object = rd_long(c, cursor += 32)) {
        const auto x = object + D::OXVAL;
        wr_long(c, x, rd_long(c, x) + delta);
    }
    saved.a8 = 0;
    saved.a11 = cursor + 32;
    if (--saved.a10)
        return sleep_task(c, display.sleep, 1, entering ? match.enter_wake : match.exit_wake, saved);
    if (entering) {
        if (eight_on_one(read_ladder_position(c))) native::hit(eight);
        else if (!spawn_intro_child(c, owner, G::ANNC_PID, round_title.entry, saved)) return 1;
        if (!spawn_intro_child(c, owner, G::SOUND_PID, match.bell, saved)) return 1;
        remove_processes_by_id(c, owner, G::PU_CHECK_PID, ProtectedProcesses::include);
        if (!spawn_intro_child(c, owner, 0, match.options, saved)) return 1;
        publish_process_locals(c, saved);
        return start_attract_button_wait(c, match.wait_return, 80);
    }
    if (!remove_process_slot(c, owner, Process(c).data_long(0), match.kill_return)) return 1;
    wr_word(c, match.halt, 0);
    delete_objects_by_id(c, text_id);
    delete_objects_by_id(c, caption_id);
    wr_long(c, match.start_time, rd_long(c, match.time));
    return die(c, display.die);
}

// Retain the original numeric entry for direct diagnostic calls.
int title_sprite_entry(gsp_t *c)
{
    auto &r = c->r;
    r[A4] = sprite_flags;
    r[A5] = text_id;
    set_result_flags(c, text_id);
    r[A6] = r[A7] = 0;
    c->z = 1;
    gsp_push(c, display.create_return);
    if (!begin_palette_object(c)) return 1;
    gsp_pop(c);
    return returns(c);
}
} // namespace

bool resume_round_button_wait(gsp_t *c, uint32_t parent)
{
    if (parent != round_title.wait_return || !gsp_native_find(round_title.entry)) return false;
    const auto saved = current_process_locals(c);
    slide_round(c, {saved.a8, saved.a9, round_ticks, saved.a11}, false);
    return true;
}

bool resume_match_button_wait(gsp_t *c, uint32_t parent)
{
    if (parent != match.wait_return || !gsp_native_find(match.entry)) return false;
    start_match_slide(c, current_process_locals(c), false);
    return true;
}

bool register_match_title(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    bind_sound_effects(s);
    bind_ladder_match(s);
    bind_process_lists(s);
    display = {s("PRCSLP"), s("SUCIDE"), s("ram_lst"), s("OBJLST"), s("WSF_W_P"), s("WSF_R_P"),
               s("LIFEBAR::__blk375#begin_obj.after_beginobjp")};
    round_title = {s("DO_ROUNDS"), s("current_round"), s("RNDPLAT"), s("RNDPLT_P"),
                   {s("RNDNUM_1"), s("RNDNUM_2"), s("RNDNUM_3"), s("RNDNUM_4")}, s("RNDNUM_P"),
                   s("LIFEBAR::LOOP_ROUNDS_ON.wake"), s("LIFEBAR::LOOP_ROUNDS_OFF.wake"),
                   s("LIFEBAR::LOOP_ROUNDS_ON.after_wait_on_butn"), s("LIFEBAR::LOOP_ROUNDS_OFF.after_delobja8"),
                   s("LIFEBAR::LOOP_ROUNDS_OFF.after_delobj")};
    blink = {s("blink_font"), s("LIFEBAR::blink_font.wake"), s("LIFEBAR::__blk375.x2.wake"), s("LIFEBAR::__blk375.x3.wake")};
    match = {s("announce_match"), s("PSTATUS"), s("HALT"), s("match_cnt"), s("PCNT"), s("round_start_time"),
             s("MTCHPLT"), s("MNMEPLT"), s("MPLTPRPP"), s("MATCH"), s("WGFS_W_P"), s("__blk375#f_t"), s("WHICH_MATCH"),
             s("ring_bell"), s("show_options"), s("LIFEBAR::__blk375.onscr_loop.wake"), s("LIFEBAR::__blk375.offscr_loop.wake"),
             s("LIFEBAR::__blk375#skip_do_rounds.after_wait_on_butn"), s("LIFEBAR::__blk375#a3set.after_beginobjp"),
             s("LIFEBAR::__blk375#offscr_loop.after_kill")};
    const auto sprite = s("__blk375#begin_obj");
    if (!error.empty()) return false;
    if (gsp_native_register_entry(round_title.entry, start_round, "round title") &&
        gsp_native_register_entry(round_title.enter_wake, [](gsp_t *c) { return advance_round(c, true); }, "round title: enter") &&
        gsp_native_register_entry(round_title.exit_wake, [](gsp_t *c) { return advance_round(c, false); }, "round title: exit") &&
        gsp_native_register_entry(sprite, title_sprite_entry, "match title sprite") &&
        gsp_native_register_entry(blink.entry, [](gsp_t *c) {
            return sleep_task(c, display.sleep, 2, blink.start_wake, current_process_locals(c));
        }, "match caption: blink") &&
        gsp_native_register_entry(blink.start_wake, start_blink, "match caption: start blinking") &&
        gsp_native_register_entry(blink.red_wake, [](gsp_t *c) {
            return blink_caption(c, read_process_task(c).locals, false);
        }, "match caption: white") &&
        gsp_native_register_entry(blink.white_wake, next_blink, "match caption: next blink") &&
        gsp_native_register_entry(match.entry, start_match, "match announcement") &&
        gsp_native_register_entry(match.enter_wake, [](gsp_t *c) { return advance_match(c, true); }, "match announcement: enter") &&
        gsp_native_register_entry(match.exit_wake, [](gsp_t *c) { return advance_match(c, false); }, "match announcement: exit")) return true;
    error = "cannot register the match and round introductions";
    return false;
}
} // namespace wwf::game

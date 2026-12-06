#include "game/display.h"
#include "game/board.h"
#include "game/screen_effects.h"
#include "machine/machine.h"
#include "video/transition_pixels.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace S = eq::sys;

video::Surface bitmap(machine::Machine &board)
{
    return {board.fb.data(), machine::kBitmapW, machine::kBitmapH};
}

void set_pixel_plane(gsp_t *c, uint32_t shadow, uint16_t control)
{
    wr_word(c, shadow, control);
    game::write_register(*machine::machine_of(c), S::SYSCTRL, control);
}

using namespace screen_dissolve;
constexpr unsigned kSecondPage = 0x100000;
constexpr unsigned kStripWidth = 0xa0;
constexpr unsigned kFirstStrip = 0x1c0;
constexpr unsigned kDissolveBatches = kTableEntries / kBatchEntries;

void fill_table(gsp_t *c, uint32_t table, uint32_t pair_step, uint32_t next_row)
{
    uint32_t offset = 0;
    for (unsigned y = 0; y < 128; ++y) {
        for (unsigned pair = 0; pair < 10; ++pair) {
            wr_long(c, table, offset);
            table += 32;
            offset += pair_step;
        }
        offset += next_row;
    }
}

void initialize_tables(gsp_t *c)
{
    native::hit(initialized);
    constexpr unsigned kNextRow = 0x2000 - 10 * 16;
    fill_table(c, dissolve.tables, 16, kNextRow);
    fill_table(c, dissolve.tables + kSecondTable, 16, kNextRow);
}

void shuffle_table(gsp_t *c, uint32_t table, unsigned random_depth)
{
    for (unsigned last = kTableEntries - 1; last; --last) {
        const auto chosen = table + 32 * draw_zero_to(c, last, random_depth);
        native::hit(shuffled);
        const auto end = table + 32 * last;
        const auto value = rd_long(c, chosen);
        wr_long(c, chosen, rd_long(c, end));
        wr_long(c, end, value);
    }
}

uint32_t copy_batch(gsp_t *c, uint32_t table, uint32_t strip_offset, uint32_t source_offset)
{
    native::hit(copied);
    auto &board = *machine::machine_of(c);
    const auto image = bitmap(board);
    uint16_t palette_latch = 0;
    for (unsigned pair = 0; pair < kBatchEntries; ++pair) {
        const auto destination_bits = rd_long(c, table) + strip_offset;
        table += 32;
        const auto source = (destination_bits + source_offset) / 8;
        const auto destination = destination_bits / 8;
        palette_latch = video::copy_transition_pair(image, source, destination);
        palette_latch = video::copy_transition_pair(image, source + image.w, destination + image.w);
    }
    game::write_register(board, S::DMACMAP, palette_latch);
    set_pixel_plane(c, dissolve.syscopy, S::SYSCINIT);
    return table;
}

int dissolve_delay(gsp_t *c, unsigned frames, uint32_t wake, const ProcessLocals &locals)
{
    set_result_flags(c, frames);
    return sleep_task(c, dissolve.sleep, frames, wake, locals);
}

int show_batch(gsp_t *c, ProcessLocals locals)
{
    native::hit(copy_tick);
    locals.a8 = copy_batch(c, locals.a8, locals.a9, locals.a10);
    locals.a11 = S::SYSCINIT;
    return dissolve_delay(c, 1, dissolve.child_wake, locals);
}

int start_array(gsp_t *c)
{
    auto task = read_process_task(c);
    if (!reserve_presentation(c, task.slot, DissolveBatch{kDissolveBatches}, 1)) return 1;
    task.locals.a10 = kSecondPage;
    return show_batch(c, task.locals);
}

int continue_array(gsp_t *c)
{
    const auto task = read_process_task(c);
    auto *slot = presentation_task(c, task.slot);
    if (!slot) return invalid_presentation(c);
    const auto *batch = resume_presentation<DissolveBatch>(c, task.slot, *slot, 1,
        [](const PresentationWords &words) -> std::optional<DissolveBatch> {
            if (!words[0] || words[0] > kDissolveBatches) return std::nullopt;
            return DissolveBatch{words[0]};
        });
    if (!batch) return invalid_presentation(c);
    if (batch->remaining == 1) {
        finish_presentation(c, *slot, 1);
        return die(c, dissolve.suicide);
    }
    revise_presentation(c, task.slot, *slot, DissolveBatch{batch->remaining - 1});
    return show_batch(c, task.locals);
}

int start_strip(gsp_t *c, ProcessLocals locals)
{
    native::hit(strip);
    locals.a8 = dissolve.tables;
    return dissolve_delay(c, 3, dissolve.draw_a, locals);
}

template<bool Second> int launch_array(gsp_t *c)
{
    auto task = read_process_task(c);
    auto &locals = task.locals;
    set_result_flags(c, dissolve.child);
    if (!spawn_process(c, task.slot, 0, dissolve.child, locals) &&
        !create_child_with_diagnostics(c, task.slot, 0, dissolve.child, locals, 0)) return 1;
    locals.a9 += kStripWidth;
    if constexpr (Second) {
        if (--locals.a10) return start_strip(c, locals);
        return dissolve_delay(c, 25, dissolve.finish, locals);
    }
    locals.a8 = dissolve.tables + kSecondTable;
    return dissolve_delay(c, 3, dissolve.draw_b, locals);
}

template<bool Second> int shuffle_array(gsp_t *c)
{
    const auto locals = read_process_task(c).locals;
    shuffle_table(c, dissolve.tables + (Second ? kSecondTable : 0), 64);
    return dissolve_delay(c, 1, Second ? dissolve.blank : dissolve.shuffle_b, locals);
}

int hide_dissolve_page(gsp_t *c)
{
    wr_word(c, dissolve.display, 0);
    return dissolve_delay(c, 1, dissolve.begin, read_process_task(c).locals);
}

int start_dissolve_strips(gsp_t *c)
{
    auto locals = read_process_task(c).locals;
    locals.a9 = kFirstStrip;
    locals.a10 = 10;
    return start_strip(c, locals);
}

int finish_dissolve(gsp_t *c)
{
    wr_word(c, dissolve.display, 1);
    c->r[A0] = 1;
    return finish_attract_return(c, dissolve.child, {AttractExit::tips_dissolve, AttractExit::bio_dissolve,
        AttractExit::score_intercontinental, AttractExit::score_world, AttractExit::score_tag,
        AttractExit::score_pin, AttractExit::score_streak});
}

using screen_scale::scale;
constexpr unsigned kScaleColorOffset = (S::SCRATCH - machine::kRamBase) / 8 + 256 * 1024;
constexpr unsigned kScalePaletteOffset = kScaleColorOffset + 128 * 1024;
static_assert(kScaleColorOffset + video::kScreenH * machine::kBitmapW <= kScalePaletteOffset);
static_assert(kScalePaletteOffset + video::kScreenH * machine::kBitmapW <= machine::kRamBytes);

int scale_tick(gsp_t *c)
{
    const auto task = read_process_task(c);
    auto *slot = presentation_task(c, task.slot);
    if (!slot) return invalid_presentation(c);
    const auto *restore = resume_presentation<ScreenScaleRestore>(c, task.slot, *slot, 2,
        [](const PresentationWords &words) -> std::optional<ScreenScaleRestore> {
            // The original field read may have sign-extended either 16-bit word.
            const auto valid_word = [](uint32_t word) { return word <= 0xffffu || word >= 0xffff8000u; };
            if (!valid_word(words[0]) || !valid_word(words[1])) return std::nullopt;
            return ScreenScaleRestore{words[0], words[1]};
        });
    if (!restore) return invalid_presentation(c);
    const auto value = rd_word(c, scale.scale);
    const auto next = value + (value >> 3);
    wr_word(c, scale.scale, next);
    if (static_cast<int32_t>(next) < 0x7000)
        return sleep_task(c, scale.prcslp, 1, scale.wake, task.locals);

    native::hit(screen_scale::finished);
    const auto [ground, display_type] = *restore;
    wr_long(c, scale.dcode, 0);
    wr_word(c, scale.gndstat, ground);
    wr_word(c, scale.dtype, display_type);
    finish_presentation(c, *slot, 2);
    c->r[A0] = display_type;
    set_result_flags(c, display_type);
    return finish_attract_return(c, scale.init_code, {AttractExit::operator_scale});
}

int scale_out(gsp_t *c)
{
    native::hit(screen_scale::start);
    const auto locals = current_process_locals(c);
    wr_word(c, scale.halt, 1);
    const auto display_type = rd_word(c, scale.dtype);
    const auto ground = rd_word(c, scale.gndstat);
    if (!reserve_presentation(c, Process(c).base, ScreenScaleRestore{ground, display_type}, 2)) return 1;
    wr_word(c, scale.scale, 0x160);
    wr_long(c, scale.dcode, scale.init_code);
    wr_word(c, scale.dtype, 0xffff);
    wr_word(c, scale.gndstat, 0);
    wr_word(c, scale.sky, 0);
    return sleep_task(c, scale.prcslp, 1, scale.wake, locals);
}

template<bool Capture> int scale_overlay(gsp_t *c)
{
    draw_screen_scale(c, Capture ? scale.init_code : scale.draw_code, c->r[B0 + 2] >> 16);
    return returns(c);
}
} // namespace

int begin_pixel_dissolve(gsp_t *c)
{
    const auto locals = current_process_locals(c);
    initialize_tables(c);
    return dissolve_delay(c, 1, dissolve.shuffle_a, locals);
}

bool register_pixel_dissolve(const Symbols &s)
{
    screen_dissolve::bind(s);
    struct Entry { uint32_t address; gsp_native_fn routine; const char *name; };
    const Entry entries[] = {
        {s("BLOW_0_TO_1"), begin_pixel_dissolve, "BLOW_0_TO_1"},
        {s("INIT_TABLES"), [](gsp_t *c) { initialize_tables(c); return returns(c); }, "INIT_TABLES"},
        {s("INIT_ARRAY"), [](gsp_t *c) { fill_table(c, c->r[A1], c->r[A4], c->r[A5]); return returns(c); }, "INIT_ARRAY"},
        {s("PAL_RAM_OFF"), [](gsp_t *c) {
            set_pixel_plane(c, dissolve.syscopy, S::SYSCINIT);
            c->r[A11] = S::SYSCINIT;
            return returns(c);
        }, "PAL_RAM_OFF"},
        {s("COPY_ARRAY"), [](gsp_t *c) {
            c->r[A8] = copy_batch(c, c->r[A8], c->r[A9], c->r[A10]);
            c->r[A11] = S::SYSCINIT;
            return returns(c);
        }, "COPY_ARRAY"},
        {s("RANDOMIZE_TABLES"), [](gsp_t *c) { shuffle_table(c, c->r[A3], 32); return returns(c); }, "RANDOMIZE_TABLES"},
        {dissolve.child, start_array, "DISPLAY_ARRAY"},
        {dissolve.child_wake, continue_array, "DISPLAY_ARRAY: wake"},
        {dissolve.shuffle_a, shuffle_array<false>, "BLOW_0_TO_1: shuffle first table"},
        {dissolve.shuffle_b, shuffle_array<true>, "BLOW_0_TO_1: shuffle second table"},
        {dissolve.blank, hide_dissolve_page, "BLOW_0_TO_1: hide page"},
        {dissolve.begin, start_dissolve_strips, "BLOW_0_TO_1: start drawing"},
        {dissolve.draw_a, launch_array<false>, "DO_NEXT_BLOCK: first array"},
        {dissolve.draw_b, launch_array<true>, "DO_NEXT_BLOCK: second array"},
        {dissolve.finish, finish_dissolve, "BLOW_0_TO_1: return"}
    };
    if (!s.error.empty()) return false;
    for (const auto &[address, routine, name] : entries) {
        if (!register_native_entry(address, routine, name)) {
            s.error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}

bool is_screen_scale_overlay(uint32_t address)
{
    const auto *entry = find_native_entry(address);
    return entry && ((address == scale.init_code && entry->fn == scale_overlay<true>) ||
                     (address == scale.draw_code && entry->fn == scale_overlay<false>));
}

void draw_screen_scale(gsp_t *c, uint32_t address, unsigned target_row)
{
    auto &board = *machine::machine_of(c);
    const auto image = bitmap(board);
    const video::ScreenSnapshot snapshot{board.ram.data() + kScaleColorOffset,
                                         board.ram.data() + kScalePaletteOffset,
                                         machine::kBitmapW};
    if (address == scale.init_code) {
        video::capture_transition_page(image, target_row ^ 0x100u, snapshot);
        const auto control = static_cast<uint16_t>(rd_word(c, scale.syscopy) | S::PALENB);
        set_pixel_plane(c, scale.syscopy, control);
        wr_long(c, scale.dcode, scale.draw_code);
    }
    const auto draw = video::draw_transition_scale(image, target_row, snapshot, rd_word(c, scale.scale));
    if (draw.palette_latch) game::write_register(board, S::DMACMAP, *draw.palette_latch);
    if (draw.clear_b0) c->r[B0] = 0;
}

bool register_screen_scale(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    screen_scale::bind(s);
    const auto entry = s("scrn_scaleout");
    if (!error.empty()) return false;
    if (!register_native_entry(entry, scale_out, "scrn_scaleout") ||
        !register_native_entry(scale.wake, scale_tick, "scrn_scaleout #lp") ||
        !register_native_entry(scale.init_code, scale_overlay<true>, "scrn_scaleout: capture screen") ||
        !register_native_entry(scale.draw_code, scale_overlay<false>, "scrn_scale: draw screen")) {
        error = "cannot register scrn_scaleout";
        return false;
    }
    return true;
}
} // namespace wwf::game

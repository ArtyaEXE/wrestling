// PROGRESS.ASM: the match ladder doors, block images, palettes and scrolling.
#include "game/match_flow.h"
#include "game/sound_effects.h"
#include "game/match_setup.h"
#include "game/palette.h"
#include "game/held_controls.h"
#include "game/ladder_logos.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "game/progress_ladder.h"
#include <utility>
#include "game/game.h"
#include "xlat/eq.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
constexpr uint32_t kSource = 32, kDestination = 64, kSize = 96, kUnclippedSource = 160, kStride = 192;
uint32_t first_block, move_entry, top, bottom, left_edge, right_edge, prcslp;
uint32_t opening_tick, opening_finish;
using native::hit;
using native::Probe;
Probe no_source("MOVE_BLOC: empty"), left("MOVE_BLOC: left half"), right("MOVE_BLOC: right half"),
    clipped("MOVE_BLOC: clip left source"), shown("MOVE_BLOC: visible"), hidden("MOVE_BLOC: hidden"),
    slide("progress screen: blocks slide (a tick)");

void finish_block(gsp_t *c, bool visible)
{
    auto &r = c->r;
    r[A1] = rd_long(c, r[A2]);
    c->n = r[A1] >> 31;
    c->v = 0;
    if (visible) {
        hit(shown);
        r[A1] |= 0x80000000u;
    } else {
        hit(hidden);
        r[A1] &= 0x7fffffffu;
        c->c = 0;  // SLL 1 followed by SRL 1.
    }
    c->z = r[A1] == 0;
    wr_long(c, r[A2], r[A1]);
}

void move_block(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t block = r[A2];
    r[A0] = rd_long(c, block + kSource);
    if (!r[A0]) {
        hit(no_source);
        c->n = c->v = 0;
        c->z = 1;
        return;
    }
    const uint32_t x = rd_word(c, block + kDestination);
    if (static_cast<int32_t>(x) >= 200) {
        hit(right);
        r[A0] = x - r[A9];
        wr_word(c, block + kDestination, r[A0]);
        const uint32_t edge = r[A0] - 400;
        if (static_cast<int32_t>(rd_word(c, right_edge)) > static_cast<int32_t>(edge))
            wr_word(c, right_edge, edge);
        r[A3] = rd_word(c, block + kSize) + edge;
        const uint32_t excess = static_cast<int32_t>(r[A3]) < 0 ? 0 : r[A3];
        wr_word(c, block, excess);
        c->c = r[A0] < 399; // MOVE_BLOC also has callers that read the comparison flags.
        return finish_block(c, static_cast<int32_t>(r[A0]) <= 399);
    }

    hit(left);
    // The low control word records the previous clip. Undo it before applying this frame's step.
    r[A0] = x - rd_word(c, block) + r[A9];
    r[A11] = r[A0];
    const uint32_t far_edge = rd_word(c, block + kSize) + r[A0];
    if (static_cast<int32_t>(rd_word(c, left_edge)) < static_cast<int32_t>(far_edge))
        wr_word(c, left_edge, far_edge);
    r[A3] = rd_long(c, block + kUnclippedSource);
    r[A1] = 0;
    if (static_cast<int32_t>(r[A0]) < 0) {
        hit(clipped);
        r[A0] = 0u - r[A0];
        r[A1] = r[A0];
        r[A5] = r[A1] * ((rd_word(c, block + 16) >> 12) & 7);
        r[A3] += r[A5];
    }
    r[A11] += r[A1];
    wr_word(c, block + kDestination, r[A11]);
    wr_word(c, block, r[A1]);
    r[A4] = rd_word(c, block + kSize);
    c->c = r[A1] < r[A4];
    const bool visible = static_cast<int32_t>(r[A1]) < static_cast<int32_t>(r[A4]);
    if (visible) wr_long(c, block + kSource, r[A3]);
    return finish_block(c, visible);
}

// The scheduler retains A8 (ticks), A9 (distance), A10 (block counter) and A11.
void move_panel_blocks(gsp_t *c, bool opening)
{
    hit(slide);
    wr_long(c, right_edge, opening ? 0 : rd_long(c, bottom));
    wr_long(c, left_edge, opening ? 0 : rd_long(c, top));
    for (unsigned i = 0; i < 14; ++i) {
        c->r[A2] = first_block + i * kStride;
        move_block(c);
    }
    c->r[A10] = 0;
    wr_long(c, bottom, rd_long(c, right_edge));
    wr_long(c, top, rd_long(c, left_edge));
}

int open_slide(gsp_t *c)
{
    move_panel_blocks(c, true);
    return sleep(c, prcslp, 1, opening_tick);
}

bool valid_door_task(gsp_t *c, bool opening)
{
    if (translated_modules()) return true;
    const auto *transition = resume_panel_transition(c, true);
    return transition && transition->opens() == opening;
}

int slide_wake(gsp_t *c)
{
    if (!valid_door_task(c, true)) return invalid_presentation(c);
    if (--c->r[A8]) return open_slide(c);
    return sleep(c, prcslp, 1, opening_finish);
}
constexpr uint32_t kBlockPalette = 128;
uint32_t initial_table, palette_slots;
Probe layout("INIT_BLOC: layout"), image_block("INIT_BLOC_STUFF: image"), new_slot("GET_PAL_BLOC: new palette"),
    existing_slot("GET_PAL_BLOC: reuse"), full_slots("GET_PAL_BLOC: full table"),
    direct_layout("progress screen: laid out blocks and logos directly");

void write_ladder_block_geometry(gsp_t *c, uint32_t block, uint32_t image)
{
    hit(image_block);
    const auto source = rd_long(c, image + eq::sys::ISAG);
    wr_long(c, block + kSource, source);
    wr_long(c, block + kUnclippedSource, source);
    wr_long(c, block + kSize, rd_long(c, image + eq::sys::ISIZEX));
}
} // namespace

uint32_t reserve_ladder_palette(gsp_t *c, uint32_t source)
{
    for (unsigned index = 0; index < eq::progress_asm::NUM_PAL_BLOC; ++index) {
        const auto slot = palette_slots + index * eq::progress_asm::P_SIZE;
        const auto palette = rd_long(c, slot);
        if (!palette) {
            hit(new_slot);
            wr_long(c, slot, source);
            wr_word(c, slot + eq::progress_asm::P_DMA_PAL_VAL, allocate_foreground_palette(c, source));
            return slot;
        }
        if (palette == source) {
            hit(existing_slot);
            return slot;
        }
    }
    hit(full_slots);
    return source;
}

namespace {
void initialize_ladder_image(gsp_t *c, uint32_t block, uint32_t image)
{
    write_ladder_block_geometry(c, block, image);
    const auto format = rd_long(c, image + eq::sys::ICTRL) << 16;
    wr_long(c, block, format | 0x80020000u);
    const auto palette = reserve_ladder_palette(c, rd_long(c, image + eq::sys::ICMAP));
    wr_long(c, block + kBlockPalette, palette);
}

} // namespace

bool get_ladder_palette_slot(gsp_t *c)
{
    const auto requested = c->r[A0];
    for (unsigned index = 0; index < eq::progress_asm::NUM_PAL_BLOC; ++index) {
        const auto slot = palette_slots + index * eq::progress_asm::P_SIZE;
        const auto palette = rd_long(c, slot);
        if (!palette) {
            hit(new_slot);
            wr_long(c, slot, requested);
            // GET_PAL_BLOC saves A1, A3 and A4. The palette allocator sees three extra stack slots.
            const auto a1 = c->r[A1], a3 = c->r[A3], a4 = c->r[A4];
            c->r[A1] = 0;
            c->r[A3] = eq::progress_asm::NUM_PAL_BLOC - index;
            c->r[A4] = slot;
            const auto color = load_palette_color(c, c->r[A0], 4);
            wr_word(c, slot + eq::progress_asm::P_DMA_PAL_VAL, color);
            c->r[A1] = a1;
            c->r[A3] = a3;
            c->r[A4] = a4;
        } else if (palette == requested) {
            hit(existing_slot);
            c->c = 0;
        } else {
            gsp_add(c, slot, eq::progress_asm::P_SIZE, 0);
            continue;
        }
        c->r[A0] = slot;
        GSP_NZ(c, slot);
        c->v = 0;
        return true;
    }
    hit(full_slots); // The original returns the requested palette address when the table is full.
    return true;
}

bool init_ladder_block_image(gsp_t *c)
{
    const auto image = c->r[A1], block = c->r[A2];
    write_ladder_block_geometry(c, block, image);
    const auto format = gsp_sll(c, rd_long(c, image + eq::sys::ICTRL), 16);
    wr_long(c, block, format | 0x80020000u);
    c->r[A0] = rd_long(c, image + eq::sys::ICMAP);
    const Frame saved_image(c), palette_call(c); // PUSH A1, CALLA GET_PAL_BLOC
    if (!get_ladder_palette_slot(c)) return false;
    wr_long(c, block + kBlockPalette, c->r[A0]);
    c->r[A1] = image;
    GSP_NZ(c, image); // PULL A1 at the assembly boundary.
    c->v = 0;
    return true;
}

bool LadderLogoTarget::place_image(gsp_t *c, uint32_t image, bool opponent)
{
    if (legacy) {
        c->r[A1] = image;
        const Frame call_frame(c);
        if (opponent) {
            const Frame saved_status(c);
            if (!init_ladder_block_image(c)) return false;
        } else if (!init_ladder_block_image(c)) return false;
        c->r[A2] = block + kStride;
    } else {
        initialize_ladder_image(c, block, image);
    }
    block += kStride;
    return true;
}

bool LadderLogoTarget::begin_opponents(gsp_t *c) const
{
    if (!legacy) return eight_on_one(read_ladder_position(c));
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], block);
    return eight_on_one(c);
}

void LadderLogoTarget::finish_opponents(gsp_t *c, uint32_t count, uint32_t remaining, uint32_t bottom,
                                       uint32_t last_height) const
{
    if (!legacy) return;
    c->r[A12] += 32;
    if (count) c->r[A9] = last_height;
    c->r[A10] = remaining;
    c->r[A11] = bottom;
}

bool setup_ladder_logos(gsp_t *c) { return render_ladder_logos(c, {c->r[A2], true}); }

namespace {
constexpr unsigned kDoorBlocks = 10;

void clear_logo_and_chip_blocks(gsp_t *c, uint32_t first)
{
    // Four logo slots and forty debris slots follow the door images.
    for (unsigned i = 0; i < 44; ++i) {
        const auto block = first + i * kStride;
        wr_long(c, block + kSource, 0);
        wr_long(c, block, 0);
    }
}

uint32_t initialize_ladder_layout(gsp_t *c)
{
    hit(layout);
    auto block = first_block;
    auto entry = initial_table;
    for (unsigned i = 0; i < kDoorBlocks; ++i, block += kStride, entry += 64) {
        initialize_ladder_image(c, block, rd_long(c, entry));
        wr_long(c, block + kDestination, rd_long(c, entry + 32));
    }
    clear_logo_and_chip_blocks(c, block);
    return block;
}

bool init_blocks(gsp_t *c)
{
    hit(layout);
    auto &r = c->r;
    r[A2] = first_block;
    r[A3] = initial_table;
    for (r[A4] = kDoorBlocks; r[A4]; --r[A4]) {
        r[A1] = rd_long(c, r[A3]);
        r[A3] += 32;
        {
            const Frame frame(c);
            if (!init_ladder_block_image(c)) return false;
        }
        wr_long(c, r[A2] + kDestination, rd_long(c, r[A3]));
        r[A3] += 32;
        r[A2] += kStride;
    }

    // A2 passes the first free block to SETUP_LOGOS after disabling four logos and forty chips.
    r[A0] = 0;
    clear_logo_and_chip_blocks(c, r[A2]);
    gsp_sub(c, r[A2] + 44 * kStride, 44 * kStride, 0); // flags returned with the first logo slot
    return true;
}
struct {
    uint32_t speed, delay, display, idle, renderer, ignore, shake, watch_pal, powerup,
             shaker, close, powers, slide_wake, finish_wake;
} door;
constexpr uint32_t kNormalDelay = 20, kFastDelay = 200 / kNormalDelay;
Probe start_open("OPEN_PROGRESS_SCREEN: open"), start_close("CLOSE_PROGRESS_SCREEN: close"),
    fast("CLOSE_PROGRESS_SCREEN: fast"), impact("CLOSE_PROGRESS_SCREEN: chips and shake");

} // namespace

bool reset_ladder_renderer(gsp_t *c)
{
    c->r[A0] = door.renderer;
    c->n = c->r[A0] >> 31;
    c->z = c->v = 0;
    wr_long(c, door.display, c->r[A0]);
    return true;
}

namespace {
int open_ladder(gsp_t *c)
{
    hit(start_open);
    if (!call_cpp<play_sound_effect>(c, {{A0, 16}})) return 1;
    c->r[A8] = rd_word(c, door.delay);
    c->r[A9] = 0u - rd_word(c, door.speed);
    return open_slide(c);
}

int return_to_process(gsp_t *c, uint32_t following_pc)
{
    set_program_counter(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
    c->r[A7] = following_pc;
    return 1;
}

int finish_door_task(gsp_t *c, bool opening)
{
    const auto *transition = resume_panel_transition(c, true);
    if (!transition || transition->opens() != opening) return invalid_presentation(c);
    c->r[A7] = opening ? door.close : door.shaker;
    return finish_panel_transition(c, *transition);
}

int finish_open(gsp_t *c)
{
    c->r[A1] = door.idle;
    wr_long(c, door.display, c->r[A1]);
    c->r[A0] = 0;
    c->z = 1;
    wr_long(c, top, 0);
    wr_long(c, bottom, 0);
    wr_word(c, door.ignore, 0);
    if (!translated_modules()) return finish_door_task(c, true);
    return_to_process(c, door.close);
    resume_match_after_open(c);
    return 1;
}

// A8 and A9 are the slide count and speed retained by the scheduler across each tick.
int close_slide(gsp_t *c)
{
    move_panel_blocks(c, false);
    return sleep(c, prcslp, 1, door.slide_wake);
}

int close_screen(gsp_t *c)
{
    hit(start_close);
    if (!create(c, 0, door.watch_pal) ||
        !create(c, eq::game::PU_CHECK_PID, door.powerup)) return 1;
    wr_long(c, door.shake, 0);
    wr_long(c, door.display, door.renderer);
    for (unsigned i = 0; i < eq::progress_asm::NUM_PAL_BLOC; ++i) wr_long(c, palette_slots + i * eq::progress_asm::P_SIZE, 0);
    wr_word(c, door.ignore, 1);
    if (owns_process_frame(c) && c->fs[0] == 16 && c->fs[1] == 32) {
        hit(direct_layout);
        if (!setup_ladder_logos(c, initialize_ladder_layout(c))) return 1;
        // The following sound's diagnostic check observes the old layout cursor.
        c->r[A3] = initial_table + kDoorBlocks * 64;
    } else {
        {
            const Frame frame(c);
            if (!init_blocks(c)) return 1;
        }
        {
            const Frame frame(c);
            if (!setup_ladder_logos(c)) return 1;
        }
    }
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x35}})) return 1;
    poll_held_controls(c);
    const bool accelerated = c->r[A0] != 0;
    if (accelerated) hit(fast);
    c->r[A8] = accelerated ? kFastDelay : kNormalDelay;
    c->r[A9] = accelerated ? kNormalDelay : kFastDelay;
    wr_word(c, door.delay, c->r[A8]);
    wr_word(c, door.speed, c->r[A9]);
    return close_slide(c);
}

int wait_for_powers(gsp_t *c)
{
    if (!valid_door_task(c, false)) return invalid_presentation(c);
    return sleep(c, prcslp, 10, door.finish_wake);
}

int close_slide_wake(gsp_t *c)
{
    if (!valid_door_task(c, false)) return invalid_presentation(c);
    if (--c->r[A8]) return close_slide(c);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xa5}})) return 1;
    if (rd_word(c, door.delay) == kFastDelay) return wait_for_powers(c);
    hit(impact);
    const auto spawned = owns_process_frame(c) ? try_create_ladder_chips(c, c->r[A13], door.shaker) : std::nullopt;
    if (!spawned) {
        {
            Frame call_frame(c);
            if (!create_ladder_chips(c)) return 1;
        }
        if (!create(c, 0, door.shaker)) return 1;
    } else if (!*spawned) return 1;
    return sleep(c, prcslp, 59, door.powers);
}

int finish_close(gsp_t *c)
{
    if (!translated_modules()) return finish_door_task(c, false);
    return_to_process(c, door.shaker);
    if (program_counter(c) == legacy_panel_return(PanelExit::scroll_doors_closed)) return finish_ladder_scroll(c);
    return resume_game_flow(c);
}

template<bool Opening> int enter_saved_door(gsp_t *c)
{
    if (!valid_door_task(c, Opening)) return invalid_presentation(c);
    if constexpr (Opening) return open_ladder(c);
    return close_screen(c);
}

}  // namespace

int move_ladder_doors(gsp_t *c, PanelTransition transition)
{
    if (!transition.uses_doors()) return invalid_presentation(c);
    if (!prepare_panel_transition(c, transition)) return 1;
    return transition.opens() ? open_ladder(c) : close_screen(c);
}

int close_ladder_from_scroll(gsp_t *c)
{
    return move_ladder_doors(c, {PanelExit::scroll_doors_closed});
}

bool register_ladder_blocks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_palette_allocation(s);
    bind_held_controls(s);
    bind_process_lists(s);
    bind_panel_returns(s);
    door = {s("WHAT_SPEED"), s("WHAT_DELAY"), s("WHICH_SCREEN"), s("DUMRETS"),
            s("BLAST_OUT_PROGRESS_TRANS"), s("IGNORE_SPECIAL"), s("SCREEN_SHAKE"), s("LOOK_FOR_PALS"),
            s("powerup_check"),
            s("SHAKE_MY_WORLD"), s("CLOSE_PROGRESS_SCREEN"), s("JUST_LOOK_FOR_POWERS"),
            s("PROGRESS::MOVE_NEXT_BLOC.wake1"), s("PROGRESS::JUST_LOOK_FOR_POWERS.wake")};
    initial_table = s("INIT_BLOC_TAB");
    opening_tick = s("PROGRESS::OPEN_NEXT_BLOC.wake1");
    opening_finish = s("PROGRESS::OPEN_NEXT_BLOC.wake2");
    palette_slots = s("PAL_BLOC_START");
    first_block = s("PROG_BLOC_START");
    move_entry = s("MOVE_BLOC");
    top = s("TOP_LEFT"); bottom = s("BOT_RIGHT");
    left_edge = s("TOP_LEFT_2"); right_edge = s("BOT_RIGHT_2");
    prcslp = s("PRCSLP");
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("RESETUP_PROGRESS"), [](gsp_t *c){ reset_ladder_renderer(c); return returns(c); }, "RESETUP_PROGRESS"},
        {s("OPEN_PROGRESS_SCREEN"), enter_saved_door<true>, "OPEN_PROGRESS_SCREEN"},
        {door.close, enter_saved_door<false>, "CLOSE_PROGRESS_SCREEN"},
        {opening_tick, slide_wake, "OPEN_PROGRESS_SCREEN: slide wake"},
        {opening_finish, finish_open, "OPEN_PROGRESS_SCREEN: return"},
        {door.slide_wake, close_slide_wake, "CLOSE_PROGRESS_SCREEN: slide wake"},
        {door.powers, wait_for_powers, "JUST_LOOK_FOR_POWERS"},
        {door.finish_wake, finish_close, "CLOSE_PROGRESS_SCREEN: return"},
        {move_entry, [](gsp_t *c) { move_block(c); return returns(c); }, "MOVE_BLOC"},
        {s("INIT_BLOC"), [](gsp_t *c) { return init_blocks(c) ? returns(c) : 1; }, "INIT_BLOC"},
        {s("INIT_BLOC_STUFF"), [](gsp_t *c) { return init_ladder_block_image(c) ? returns(c) : 1; }, "INIT_BLOC_STUFF"},
        {s("GET_PAL_BLOC"), [](gsp_t *c) { return get_ladder_palette_slot(c) ? returns(c) : 1; }, "GET_PAL_BLOC"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game

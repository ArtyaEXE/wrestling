// PROGRESS.ASM match ladder, SCREEN.ASM line transition and display queue.
#include "game/background.h"
#include "game/display.h"
#include "game/wrestler_sprites.h"
#include "game/mproc.h"
#include "game/progress_ladder.h"
#include "game/screen_bars.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {

// Bit offsets in the chip process and its display block.
constexpr uint32_t kBlock = eq::mproc::PDATA + 0x20, kAnimation = eq::mproc::PDATA + 0x40,
                   kDelay = eq::mproc::PDATA + 0x60;
constexpr uint32_t kSource = 0x20, kDestination = 0x40;
uint32_t move_bits_addr, prclsp, sucide;

using native::Probe;
using native::hit;
Probe tick("MOVE_BITS: a tick"), removed("MOVE_BITS: off the bottom"),
    waiting("MOVE_BITS: keep current frame"), advance("MOVE_BITS: the next frame"), jump("MOVE_BITS: animation jump");

void animate_chip(gsp_t *c, uint32_t process, uint32_t block)
{
    const uint32_t remaining = rd_word(c, process + kDelay) - 1;
    if (remaining) {
        hit(waiting);
        wr_word(c, process + kDelay, remaining);
        return;
    }

    hit(advance);
    uint32_t cursor = rd_long(c, process + kAnimation);
    uint32_t delay = rd_word(c, cursor);
    while (static_cast<int32_t>(delay) < 0) {
        hit(jump);
        cursor = rd_long(c, cursor + 16);
        delay = rd_word(c, cursor);
    }
    const uint32_t image = rd_long(c, cursor + 16);
    wr_word(c, process + kDelay, delay);
    wr_long(c, block + kSource, rd_long(c, image + eq::sys::ISAG));
    wr_long(c, process + kAnimation, cursor + 48);
}

int move_bits(gsp_t *c)
{
    hit(tick);
    const uint32_t process = c->r[A13];
    const uint32_t block = rd_long(c, process + kBlock);
    // CREATE_BITS gives the process Y, Y velocity, X, X velocity in A8..A11 (16.16).
    auto motion = c->running_slice == GSP_DIRECT_TASK && owns_process_frame(c) ? load_process_locals(c, process) :
                      ProcessLocals{c->r[A8], c->r[A9], c->r[A10], c->r[A11]};
    motion.a9 += eq::game::GRAVITY - 0x3000;
    motion.a8 += motion.a9;
    if (static_cast<int32_t>(motion.a8) >= (255 << 16)) {
        hit(removed);
        publish_process_locals(c, motion);
        c->r[A0] = 0;
        wr_long(c, block + kSource, 0);
        return die(c, sucide);
    }
    motion.a10 += motion.a11;
    wr_long(c, block + kDestination, (motion.a8 & ~0xffffu) | (motion.a10 >> 16));
    animate_chip(c, process, block);
    publish_process_locals(c, motion);
    return sleep(c, LoopSleep{prclsp}, 1, move_bits_addr);
}

struct { uint32_t first, table; } sparks;
Probe burst("CREATE_BITS: burst"), next_group("CREATE_BITS: new group height"), made_chip("CREATE_BITS: initialized chip"),
    direct_burst("progress screen: spawned debris directly");

uint32_t chip_random(gsp_t *c, uint32_t limit)
{
    return draw_zero_to(c, limit);
}

void write_chip_appearance(gsp_t *c, uint32_t block, uint32_t child, uint32_t entry, uint32_t image, uint32_t palette)
{
    wr_long(c, block + 128, palette);
    wr_long(c, block + kSource, rd_long(c, image + eq::sys::ISAG));
    wr_long(c, block + 96, rd_long(c, image + eq::sys::ISIZEX));
    wr_long(c, block, (rd_word(c, image + eq::sys::ICTRL) << 16) | 0x80020000u);
    wr_long(c, child + kAnimation, rd_long(c, entry + 32));
    wr_word(c, child + kDelay, 2);
    hit(made_chip);
}
} // namespace

bool create_ladder_chips(gsp_t *c)
{
    hit(burst);
    uint32_t height_limit = 40;
    auto block = sparks.first;
    for (unsigned remaining = 40; remaining; --remaining, block += 192) {
        if ((remaining & 3u) == 0) {
            hit(next_group);
            c->r[A8] = chip_random(c, height_limit) << 16;
            height_limit += 20;
        }
        // The saved count, process pointer and table entry change the SP mixed into RNDRNG0.
        Frame saved_count(c);
        c->r[A9] = 0u - chip_random(c, 0x58000);
        c->r[A10] = 200u << 16;
        c->r[A11] = chip_random(c, 0x80000) - 0x40000;
        if (!create(c, 0, move_bits_addr)) return false;
        const auto child = c->r[A0];
        wr_long(c, child + kBlock, block);
        wr_long(c, block + kDestination, c->r[A8] | 200u);

        Frame saved_child(c);
        const auto entry = sparks.table + (chip_random(c, 13) << 7);
        const auto image = rd_long(c, entry);
        c->r[A0] = rd_long(c, entry + 64);
        {
            Frame saved_entry(c), palette_call(c);
            if (!get_ladder_palette_slot(c)) return false;
        }
        write_chip_appearance(c, block, child, entry, image, c->r[A0]);
    }
    c->r[A10] = 0; // Inherited by the screen-shake process created immediately after the burst.
    return true;
}

std::optional<bool> try_create_ladder_chips(gsp_t *c, uint32_t parent, uint32_t shaker)
{
    constexpr unsigned chips = 40;
    // Reserve capacity for the complete burst and the following shaker before changing the game state.
    if (!can_spawn_processes(c, move_bits_addr, chips + 1) || !can_spawn_processes(c, shaker, 1)) return std::nullopt;

    hit(burst);
    hit(direct_burst);
    ProcessLocals motion{};
    uint32_t height_limit = 40;
    auto block = sparks.first;
    for (unsigned remaining = chips; remaining; --remaining, block += 192) {
        // The original has the burst return, then the saved count and the saved child below it.
        if ((remaining & 3u) == 0) {
            hit(next_group);
            motion.a8 = draw_zero_to(c, height_limit, 64) << 16;
            height_limit += 20;
        }
        motion.a9 = 0u - draw_zero_to(c, 0x58000, 96);
        motion.a10 = 200u << 16;
        motion.a11 = draw_zero_to(c, 0x80000, 96) - 0x40000;
        const auto child = spawn_process(c, parent, 0, move_bits_addr, motion);
        if (!child) return false;
        wr_long(c, *child + kBlock, block);
        wr_long(c, block + kDestination, motion.a8 | 200u);

        const auto entry = sparks.table + (draw_zero_to(c, 13, 128) << 7);
        const auto image = rd_long(c, entry);
        const auto palette = reserve_ladder_palette(c, rd_long(c, entry + 64));
        write_chip_appearance(c, block, *child, entry, image, palette);
    }
    motion.a10 = 0;
    publish_process_locals(c, motion);
    return spawn_process(c, parent, 0, shaker, motion).has_value();
}

namespace {
uint32_t shake;

uint32_t prcslp;

// PROGRESS.ASM screen effects. SHAKE_TABLE alternates a packed XY offset and a delay in ticks.
uint32_t shake_wake;
uint32_t shake_table, flash_process, refresh;
Probe shake_step("SHAKE_MY_WORLD: a step"), shake_done("SHAKE_MY_WORLD: end"),
    refresh_tick("DO_SET_IMAGE_AND_FLASH: tick"), create_flash("SET_IMAGE_AND_FLASH: create flash"),
    skip_flash("SET_IMAGE_AND_FLASH: skip flash");

int shake_next(gsp_t *c)
{
    const auto offset = rd_long(c, c->r[A8]);
    c->r[A8] += 32;
    wr_long(c, shake, offset);
    if (!offset) {
        hit(shake_done);
        return die(c, sucide);
    }
    hit(shake_step);
    const auto delay = rd_long(c, c->r[A8]);
    c->r[A8] += 32;
    return sleep(c, prcslp, delay, shake_wake);
}

int shake_world(gsp_t *c)
{
    c->r[A8] = shake_table;
    return shake_next(c);
}

}  // namespace

bool update_ladder_images(gsp_t *c)
{
    if (!call_cpp<layout_wrestler_sprites>(c)) return false;
    c->r[A0] = rd_word(c, eq::gsp::HCOUNT) & 3u;
    const bool zero = c->r[A0] == 0;
    c->z = zero;
    if (!zero) {
        hit(skip_flash);
        return true;
    }
    hit(create_flash);
    return create(c, 0, flash_process);
}

namespace {
int refresh_images(gsp_t *c)
{
    hit(refresh_tick);
    if (!call_cpp<update_main_background>(c)) return 1;
    {
        const Frame frame(c);
        if (!update_ladder_images(c)) return 1;
    }
    return sleep(c, LoopSleep{prclsp}, 1, refresh);
}

uint32_t switch_addr, skirt_palette, skirt_table, high_wake, low_wake;
Probe palette_tick("LOOK_FOR_PALS: a tick"), counted_press("LOOK_FOR_PALS: press"),
    released("LOOK_FOR_PALS: release"), selected("LOOK_FOR_PALS: selected");

bool switch_bit_set(gsp_t *c)
{
    return (native::in_word(c, native::kInSwitch, rd_long(c, switch_addr)) & 0x20u) != 0;
}

int wait_for_button(gsp_t *c, bool high)
{
    return sleep(c, prcslp, 1, high ? high_wake : low_wake);
}

int look_for_pals(gsp_t *c)
{
    c->r[A10] = 0;
    wr_word(c, skirt_palette, 0);
    c->r[A8] = 30;
    return wait_for_button(c, switch_bit_set(c));
}

template <bool WasHigh>
int palette_wake(gsp_t *c)
{
    hit(palette_tick);
    --c->r[A8];
    const bool high = switch_bit_set(c);
    // A transition gets another sample even when the 30-tick window just ended.
    if (high != WasHigh) {
        if (WasHigh) {
            hit(counted_press);
            ++c->r[A10];
        } else {
            hit(released);
        }
    } else if (static_cast<int32_t>(c->r[A8]) <= 0) {
        hit(selected);
        const auto slot = c->r[A10] & 7u;
        wr_word(c, skirt_palette, rd_word(c, skirt_table + 16 * slot));
        return die(c, sucide);
    }
    return wait_for_button(c, high);
}

} // namespace

bool register_ladder(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    if (!bind_display_dma(s)) return false;
    bind_background_scene(s);
    bind_wrestler_sprites(s);
    bind_process_lists(s);
    move_bits_addr = s("MOVE_BITS");
    prclsp = s("PRCLSP");
    sucide = s("SUCIDE");
    sparks = {s("PROG_BLOC_START") + 14 * 192, s("RANDOM_SPARK_TAB")};
    shake = s("SCREEN_SHAKE");
    prcslp = s("PRCSLP");
    high_wake = s("PROGRESS::CHECK_BUT_DOWN.wake");
    low_wake = s("PROGRESS::CHECK_BUT_UP.wake");
    switch_addr = s("_switch_addr");
    skirt_palette = s("WHICH_SKIRT_PAL");
    skirt_table = s("WHICH_SKIRT_PALLETE");
    shake_wake = s("PROGRESS::SHAKE_IT_BABY.wake");
    shake_table = s("SHAKE_TABLE");
    flash_process = s("RANDOM_FLASHES");
    refresh = s("PROGRESS::DO_SET_IMAGE_AND_FLASH.wake");
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"CREATE_BITS", [](gsp_t *c) { return create_ladder_chips(c) ? returns(c) : 1; }}, {"MOVE_BITS", move_bits},
        {"DUMRETS", returns},
        {"SHAKE_MY_WORLD", shake_world},
        {"SET_IMAGE_AND_FLASH", [](gsp_t *c) { return update_ladder_images(c) ? returns(c) : 1; }}, {"DO_SET_IMAGE_AND_FLASH", refresh_images},
        {"LOOK_FOR_PALS", look_for_pals}
    };
    if (!error.empty()) return false;
    for (const auto &[name, fn] : entries) {
        const uint32_t address = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    struct Resume { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Resume resumes[] = {
        {shake_wake, shake_next, "SHAKE_MY_WORLD: wake"},
        {high_wake, palette_wake<true>, "CHECK_BUT_DOWN: wake"}, {low_wake, palette_wake<false>, "CHECK_BUT_UP: wake"}
    };
    for (const auto &[addr, fn, name] : resumes) {
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return register_progress_overlays(s) && register_screen_bars(s);
}
}  // namespace wwf::game

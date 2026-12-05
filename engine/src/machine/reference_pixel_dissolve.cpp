// Reference entry points preserve SCREEN.ASM's register and video-bus observations.
#include "game/high_scores.h"
#include "game/screen_effects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
using namespace screen_dissolve;
void shuffle_table(gsp_t *c)
{
    const auto table = c->r[A3];
    for (c->r[A2] = 1279; c->r[A2]; --c->r[A2]) {
        draw_zero_to(c, c->r[A2]);
        native::hit(shuffled);
        c->r[A0] = table + 32u * c->r[A0];
        c->r[A4] = gsp_add(c, 32u * c->r[A2], table, 0);
        c->r[A14] = rd_long(c, c->r[A0]);
        wr_long(c, c->r[A0], rd_long(c, c->r[A4]));
        wr_long(c, c->r[A4], c->r[A14]);
        GSP_NZ(c, c->r[A14]);
        c->v = 0;
    }
}

void init_pixel_array(gsp_t *c)
{
    c->r[A0] = 0;
    for (c->r[A3] = 128; c->r[A3]; --c->r[A3]) {
        for (c->r[A2] = 10; c->r[A2]; --c->r[A2]) {
            wr_long(c, c->r[A1], c->r[A0]);
            c->r[A1] += 32;
            c->r[A0] += c->r[A4];
        }
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A5], 0);
    }
}

void init_pixel_tables(gsp_t *c)
{
    native::hit(initialized);
    c->r[A4] = 16;
    c->r[A5] = 0x2000 - 10 * 16;
    c->r[A1] = dissolve.tables;
    { Frame frame(c); init_pixel_array(c); }
    c->r[A1] = dissolve.tables + kSecondTable;
    init_pixel_array(c);
}

void normal_pixel_plane(gsp_t *c)
{
    c->r[A11] = eq::sys::SYSCINIT;
    GSP_NZ(c, c->r[A11]);
    c->v = 0;
    wr_word(c, eq::sys::SYSCTRL, c->r[A11]);
    wr_word(c, dissolve.syscopy, c->r[A11]);
}

void copy_pixel_array(gsp_t *c)
{
    native::hit(copied);
    gsp_push(c, gsp_get_st(c));
    c->st_rest &= ~GSP_ST_IE;
    c->r[A7] = eq::sys::DMACMAP;
    c->r[A11] = eq::sys::SYSCINIT;
    c->r[A5] = eq::sys::SYSCINIT & ~eq::sys::PALENB;
    for (c->r[A2] = 256; c->r[A2]; --c->r[A2]) {
        c->r[A3] = rd_long(c, c->r[A8]) + c->r[A9];
        c->r[A8] += 32;
        c->r[A0] = c->r[A3] + c->r[A10];
        for (const auto row : {0u, 0x1000u}) {
            wr_word(c, eq::sys::SYSCTRL, c->r[A5]);
            wr_word(c, c->r[A7], rd_word(c, c->r[A0] + row));
            wr_word(c, eq::sys::SYSCTRL, c->r[A11]);
            wr_word(c, c->r[A3] + row, rd_word(c, c->r[A0] + row));
        }
    }
    gsp_set_st(c, gsp_pop(c));
}

int dissolve_delay(gsp_t *c, unsigned ticks, uint32_t wake)
{
    GSP_NZ(c, ticks);
    c->v = 0;
    return sleep(c, dissolve.sleep, ticks, wake);
}

int copy_pixel_batch(gsp_t *c)
{
    native::hit(copy_tick);
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], c->r[A0]);
    { Frame frame(c); copy_pixel_array(c); }
    { Frame frame(c); normal_pixel_plane(c); }
    return dissolve_delay(c, 1, dissolve.child_wake);
}

int display_pixel_array(gsp_t *c)
{
    c->r[A10] = 0x100000; // page 1 to page 0
    { Frame frame(c); normal_pixel_plane(c); }
    c->r[A0] = 5;
    return copy_pixel_batch(c);
}

int continue_pixel_array(gsp_t *c)
{
    c->r[A0] = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    return --c->r[A0] ? copy_pixel_batch(c) : die(c, dissolve.suicide);
}

int start_pixel_pair(gsp_t *c)
{
    native::hit(strip);
    c->r[A8] = dissolve.tables;
    return dissolve_delay(c, 3, dissolve.draw_a);
}

template<bool Second> int launch_pixel_array(gsp_t *c)
{
    GSP_NZ(c, dissolve.child);
    c->v = 0;
    if (!create(c, 0, dissolve.child)) return 1;
    c->r[A9] = gsp_add(c, c->r[A9], 0xa0, 0);
    if constexpr (Second) {
        c->r[A10] = gsp_sub(c, c->r[A10], 1, 0);
        return c->r[A10] ? start_pixel_pair(c) : dissolve_delay(c, 25, dissolve.finish);
    }
    c->r[A8] = dissolve.tables + kSecondTable;
    return dissolve_delay(c, 3, dissolve.draw_b);
}

template<bool Second> int shuffle_pixel_array(gsp_t *c)
{
    c->r[A3] = dissolve.tables + (Second ? kSecondTable : 0);
    { Frame frame(c); shuffle_table(c); }
    return dissolve_delay(c, 1, Second ? dissolve.blank : dissolve.shuffle_b);
}

int finish_pixel_dissolve(gsp_t *c)
{
    c->r[A0] = 1;
    wr_word(c, dissolve.display, 1);
    const auto parent = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = dissolve.child;
    if (!resume_score_dissolve(c, parent)) c->pc = parent;
    return 1;
}

} // namespace

int begin_pixel_dissolve(gsp_t *c)
{
    { Frame frame(c); init_pixel_tables(c); }
    return dissolve_delay(c, 1, dissolve.shuffle_a);
}

bool register_pixel_dissolve(const Symbols &s)
{
    bind(s);
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("BLOW_0_TO_1"), begin_pixel_dissolve, "BLOW_0_TO_1"},
        {s("INIT_TABLES"), [](gsp_t *c) { init_pixel_tables(c); return returns(c); }, "INIT_TABLES"},
        {s("INIT_ARRAY"), [](gsp_t *c) { init_pixel_array(c); return returns(c); }, "INIT_ARRAY"},
        {s("PAL_RAM_OFF"), [](gsp_t *c) { normal_pixel_plane(c); return returns(c); }, "PAL_RAM_OFF"},
        {s("COPY_ARRAY"), [](gsp_t *c) { copy_pixel_array(c); return returns(c); }, "COPY_ARRAY"},
        {s("RANDOMIZE_TABLES"), [](gsp_t *c) { shuffle_table(c); return returns(c); }, "RANDOMIZE_TABLES"},
        {dissolve.child, display_pixel_array, "DISPLAY_ARRAY"},
        {dissolve.child_wake, continue_pixel_array, "DISPLAY_ARRAY: wake"},
        {dissolve.shuffle_a, shuffle_pixel_array<false>, "BLOW_0_TO_1: shuffle first table"},
        {dissolve.shuffle_b, shuffle_pixel_array<true>, "BLOW_0_TO_1: shuffle second table"},
        {dissolve.blank, [](gsp_t *c) {
            wr_word(c, dissolve.display, 0);
            return dissolve_delay(c, 1, dissolve.begin);
        }, "BLOW_0_TO_1: hide page"},
        {dissolve.begin, [](gsp_t *c) {
            c->r[A9] = 0x1c0;
            c->r[A10] = 10;
            return start_pixel_pair(c);
        }, "BLOW_0_TO_1: start drawing"},
        {dissolve.draw_a, launch_pixel_array<false>, "DO_NEXT_BLOCK: first array"},
        {dissolve.draw_b, launch_pixel_array<true>, "DO_NEXT_BLOCK: second array"},
        {dissolve.finish, finish_pixel_dissolve, "BLOW_0_TO_1: return"}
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
} // namespace wwf::game

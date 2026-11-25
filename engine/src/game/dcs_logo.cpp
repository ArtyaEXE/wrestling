// ATTRACT.ASM: the DCS logo is drawn into the current framebuffer page, four pixels per word pair.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t setup, palette, page, pixels; } logo;
constexpr int B1 = B0 + 1, B2 = B0 + 2;
constexpr uint32_t kPaletteReady = 0xff8db340u, kSpinStart = 0xff8db530u;
constexpr uint32_t kSpinGroup = 0xff8db720u, kSpinRow = 0xff8db800u, kSpinDone = 0xff8db840u;
native::Probe paletteSetup("DCS logo: SET_UP_PAL"), spinning("DCS logo: a flying pixel group");

int set_dma_palette(gsp_t *c)
{
    auto &r = c->r;
    native::push_regs(c, {A2, A3, A4, A5, A6, A7, A9});
    r[A2] = 0x01000100u;
    r[A4] = 0x00040004u;
    r[A5] = 0;
    r[A6] = 0x20000000u;
    r[A9] = 0xe0020000u;
    r[A7] = native::mov(c, eq::sys::DMAREGS);
    // The final write starts the blit; the original programs the registers in descending order.
    for (const auto reg : {A2, A3, A4, A5, A6, A9}) {
        r[A7] -= 32;
        wr_long(c, r[A7], r[reg]);
    }
    native::pop_regs(c, {A9, A7, A6, A5, A4, A3, A2});
    return returns(c);
}

int prepare_palette(gsp_t *c)
{
    native::hit(paletteSetup);
    c->r[B2] = native::mov_ld(c, c->r[B1], 1);
    return c->n ? native::continue_original(c, logo.setup) : set_dma_palette(c);
}

uint32_t page_address(gsp_t *c)
{
    c->r[A14] = gsp_sll(c, rd_word(c, logo.page + 16), 12);
    return (rd_word(c, logo.page) << 3) | c->r[A14];
}

int spin_rows(gsp_t *c)
{
    auto &r = c->r;
    do {
        do {
            native::hit(spinning);
            const auto group = r[A12];
            r[A7] = rd_long(c, group);
            r[A6] = rd_long(c, group + 32);
            r[A2] = rd_long(c, group + 64);
            r[A1] = rd_long(c, group + 96) + r[A2];
            r[A0] = rd_long(c, group + 128) + r[A1];
            wr_long(c, group + 128, r[A0]);
            wr_long(c, group + 96, r[A1]);
            r[A0] = (gsp_sra(c, r[A0], 13) & r[A11]) + r[A10];
            gsp_st(c, r[A0], 1, r[A7]);
            gsp_st(c, r[A0] + 0x1000, 1, r[A6]);
            r[A12] = group + 96 + r[A5];
        } while (--r[A13]);
        r[A10] = gsp_add(c, r[A10], r[A4], 0);
        r[A13] = native::mov(c, 31);
    } while (--r[A9]);
    return returns(c);
}

int spin_next_row(gsp_t *c)
{
    c->r[A10] = gsp_add(c, c->r[A10], c->r[A4], 0);
    c->r[A13] = native::mov(c, 31);
    return --c->r[A9] ? spin_rows(c) : returns(c);
}

int start_spin(gsp_t *c)
{
    auto &r = c->r;
    r[A5] = 64;
    r[A10] = page_address(c) + 0x4c000u;
    r[A9] = 44;
    r[A13] = 31;
    r[A4] = 0x2000;
    r[A11] = 0xffff8;
    r[A12] = logo.pixels;
    return spin_rows(c);
}

int spin_logo(gsp_t *c)
{
    c->r[B1] = eq::sys::DMACTRL;
    c->r[A3] = native::mov_ld(c, logo.palette, 0);
    return native::call_original(c, logo.setup, kSpinStart);
}
constexpr uint32_t kFallStart = 0xff8daf50u, kFallGroup = 0xff8db120u, kFallY = 0xff8db160u, kPlot = 0xff8db190u;
constexpr uint32_t kCount = 0xff8db260u, kFallDone = 0xff8db270u, kBounce = 0xff8db290u, kBounceDone = 0xff8db300u;
native::Probe falling("DCS logo: a falling pixel group"), settled("DCS logo: a group at rest (no plot)"),
              bounced("DCS logo: a group bounces");

int finish_fall(gsp_t *c)
{
    gsp_set_st(c, gsp_pop(c));
    return returns(c);
}

void save_fall_position(gsp_t *c)
{
    auto &r = c->r;
    for (const auto reg : {A0, A1, A2}) {
        r[A8] -= 32;
        wr_long(c, r[A8], r[reg]);
    }
}

void stop_group(gsp_t *c)
{
    native::hit(bounced);
    c->r[A2] = 0u - c->r[A4];
    save_fall_position(c);
    c->r[A8] += c->r[A12];
}

void plot_group(gsp_t *c)
{
    native::hit(falling);
    auto &r = c->r;
    r[A1] += r[A3];
    save_fall_position(c);
    r[A0] &= r[A13];
    r[A1] = ((r[A1] & r[A11]) | r[A0]) + r[A10];
    gsp_st(c, r[A1], 1, r[A7]);
    gsp_st(c, r[A1] + 0x1000, 1, r[A6]);
    gsp_st(c, r[A1] + 0x2000, 1, r[A5]);
    r[A8] += r[A12];
}

void move_down(gsp_t *c)
{
    c->r[A0] += c->r[A2];
    if (static_cast<int32_t>(c->r[A0]) >= static_cast<int32_t>(c->r[A14])) stop_group(c);
    else plot_group(c);
}

int falling_groups(gsp_t *c)
{
    auto &r = c->r;
    do {
        for (const auto reg : {A7, A6, A5, A3, A2, A1, A0}) {
            r[reg] = rd_long(c, r[A8]);
            r[A8] += 32;
        }
        r[A2] += r[A4];
        if (r[A2]) move_down(c);
        else native::hit(settled);
    } while (--r[A9]);
    return finish_fall(c);
}

int remaining_groups(gsp_t *c) { return --c->r[A9] ? falling_groups(c) : finish_fall(c); }

int start_fall(gsp_t *c)
{
    auto &r = c->r;
    r[A4] = 0x1f0;
    r[A9] = 966;
    r[A12] = 3 * 32;
    r[A10] = page_address(c);
    r[A14] = 0xfa000;
    r[A13] = 0xff000;
    r[A11] = native::mov(c, 0xffff8);
    gsp_push(c, gsp_get_st(c));
    c->st_rest &= ~GSP_ST_IE;
    r[A8] = logo.pixels;
    return falling_groups(c);
}

int fall_logo(gsp_t *c)
{
    c->r[B1] = eq::sys::DMACTRL;
    c->r[A3] = native::mov_ld(c, logo.palette, 0);
    return native::call_original(c, logo.setup, kFallStart);
}

} // namespace

bool register_dcs_logo(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    logo = {s("SET_UP_PAL"), s("DCS_PAL"), s("page_addr"), s("DCS_BIT_TABLE")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {logo.setup, prepare_palette, "SET_UP_PAL"}, {kPaletteReady, set_dma_palette, "SET_UP_PAL: write registers"},
        {s("ADD_PIXEL_ROT"), spin_logo, "ADD_PIXEL_ROT"}, {kSpinStart, start_spin, "ADD_PIXEL_ROT: setup"},
        {kSpinGroup, spin_rows, "NEXT_PIXEL_ROT"}, {kSpinRow, spin_next_row, "ADD_PIXEL_ROT: next row"},
        {kSpinDone, returns, "ADD_PIXEL_ROT: done"},
        {s("ADD_PIXEL_VEL"), fall_logo, "ADD_PIXEL_VEL"}, {kFallStart, start_fall, "ADD_PIXEL_VEL: setup"},
        {kFallGroup, falling_groups, "NEXT_PIXEL_VEL"},
        {kFallY, [](gsp_t *c){ move_down(c); return remaining_groups(c); }, "ADD_PIXEL_VEL: update Y"},
        {kPlot, [](gsp_t *c){ plot_group(c); return remaining_groups(c); }, "ADD_PIXEL_VEL: draw group"},
        {kCount, remaining_groups, "ADD_PIXEL_VEL: next group"},
        {kBounce, [](gsp_t *c){ stop_group(c); return remaining_groups(c); }, "ADD_PIXEL_VEL: bounce"},
        {kFallDone, finish_fall, "ADD_PIXEL_VEL: done"}, {kBounceDone, finish_fall, "ADD_PIXEL_VEL: last bounce"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

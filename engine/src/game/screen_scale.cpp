// DISPLAY.ASM scrn_scaleout (JSRP): the screen scaled out by the display code (dcode_p) a tick at a time, the
// ground and display type off meanwhile.
#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t halt, dtype, gndstat, scale, init_code, draw_code, dcode, sky, prcslp, wake, syscopy;
} a;
namespace D = eq::display;
namespace S = eq::sys;
constexpr uint32_t kPixels = S::SCRATCH + 8 * 256 * 1024;
constexpr uint32_t kPalettes = kPixels + 8 * 128 * 1024;
constexpr uint32_t kPitch = machine::kBitmapW * 8;
constexpr unsigned kWidth = 400, kHeight = 254;

native::Probe start("scrn_scaleout"), finished("scrn_scaleout: scaled out");

// PUSHP / PULLP of one register (field 1 on a12).
void push_process(gsp_t *c, uint32_t value)
{
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, value);
}
uint32_t pull_process(gsp_t *c)
{
    const auto value = gsp_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    set_result_flags(c, value);
    return value;
}

// #lp: the scale grows by an eighth a tick up to 0x7000; then the display code off, the ground and type back; RETP.
int scale_tick(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = a.scale;
    r[A5] = rd_word(c, r[A14]);
    r[A0] = gsp_srl(c, r[A5], 3);
    r[A5] = gsp_add(c, r[A5], r[A0], 0);
    wr_word(c, r[A14], r[A5]);
    gsp_sub(c, r[A5], 0x7000, 0);
    if (c->n ^ c->v) return sleep(c, a.prcslp, 1, a.wake);
    native::hit(finished);
    r[A0] = 0;
    gsp_st(c, a.dcode, 1, 0);
    r[A0] = pull_process(c);
    wr_word(c, a.gndstat, r[A0]);
    r[A0] = pull_process(c);
    wr_word(c, a.dtype, r[A0]);
    const auto back = rd_long(c, r[A12]);
    r[A12] += 32;
    r[A7] = a.init_code;  // EXGPC in RETP: the address after it
    c->pc = back;
    return 1;
}

int scale_out(gsp_t *c)
{
    auto &r = c->r;
    native::hit(start);
    r[A0] = 1;
    wr_word(c, a.halt, 1);
    r[A0] = rd_word(c, a.dtype);
    push_process(c, r[A0]);
    r[A0] = rd_word(c, a.gndstat);
    push_process(c, r[A0]);
    r[A0] = 0x160;
    wr_word(c, a.scale, r[A0]);
    r[A0] = a.init_code;
    gsp_st(c, a.dcode, 1, r[A0]);
    r[A0] = 0xFFFFFFFFu;
    wr_word(c, a.dtype, r[A0]);
    r[A0] = 0;
    wr_word(c, a.gndstat, 0);
    wr_word(c, a.sky, 0);
    return sleep(c, a.prcslp, 1, a.wake);
}

// SCRN_COPY stores the shown page in two planes so the next frames can shrink the frozen screen.
void capture_screen(gsp_t *c)
{
    const auto visible = ((c->r[B0 + 2] >> 16) ^ 0x100u) * kPitch + D::SCRNXP * 8;
    auto control = rd_word(c, a.syscopy) | S::PALENB;
    for (const auto plane : {kPixels, kPalettes}) {
        if (plane == kPalettes) control &= ~S::PALENB;
        wr_word(c, a.syscopy, control);
        wr_word(c, S::SYSCTRL, control);
        for (unsigned y = 0; y < kHeight; ++y)
            for (unsigned x = 0; x < kWidth * 8; x += 32)
                wr_long(c, plane + y * kPitch + x, rd_long(c, visible + y * kPitch + x));
    }
    control |= S::PALENB;
    wr_word(c, a.syscopy, control);
    wr_word(c, S::SYSCTRL, control);
}

void draw_scaled(gsp_t *c)
{
    unsigned scale = rd_word(c, a.scale);
    unsigned pairs, x, y, group;
    if (scale < 0x168) {
        scale = 0x140;
        pairs = 160;
        x = 40;
        y = 25;
        group = 4;
    } else if (scale < 0x190) {
        scale = 0x180;
        pairs = 132;
        x = 68;
        y = 42;
        group = 2;
    } else {
        pairs = (200 * 256 + scale - 1) / scale;
        x = 200 - 2 * ((100 * 256) / scale);
        y = 127 - (127 * 256) / scale;
        group = 0;
    }

    const auto page = (c->r[B0 + 2] >> 16) + y;
    auto target = page * kPitch + (D::SCRNXP + x) * 8;
    for (unsigned source_y = 0; source_y < kHeight * 256; source_y += scale) {
        const auto row = (source_y >> 8) * kPitch;
        for (unsigned pair = 0; pair < pairs; ++pair) {
            const unsigned source = group ? pair + pair / group : (pair * scale) >> 8;
            const auto offset = row + source * 16;
            wr_word(c, S::DMACMAP, rd_word(c, kPalettes + offset));
            wr_word(c, target + pair * 16, rd_word(c, kPixels + offset));
        }
        target += kPitch;
    }
    if (group) c->r[B0] = 0;
}

int start_overlay(gsp_t *c)
{
    draw_screen_scale(c, a.init_code);
    return returns(c);
}

int continue_overlay(gsp_t *c)
{
    draw_scaled(c);
    return returns(c);
}
} // namespace

bool is_screen_scale_overlay(uint32_t address)
{
    const auto *entry = gsp_native_find_entry(address);
    return entry && ((address == a.init_code && entry->fn == start_overlay) ||
                     (address == a.draw_code && entry->fn == continue_overlay));
}

void draw_screen_scale(gsp_t *c, uint32_t address)
{
    if (address == a.init_code) {
        capture_screen(c);
        wr_long(c, a.dcode, a.draw_code);
    }
    draw_scaled(c);
}

bool register_screen_scale(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    a = {s("HALT"), s("dtype"), s("gndstat"), s("scrnscl"), s("__blk271#initcode"), s("scrn_scale"),
         s("dcode_p"), s("IRQSKYE"), s("PRCSLP"), s("DISPLAY::__blk271.lp.wake"), s("SYSCOPY")};
    const auto entry = s("scrn_scaleout");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(entry, scale_out, "scrn_scaleout") ||
        !gsp_native_register_entry(a.wake, scale_tick, "scrn_scaleout #lp") ||
        !gsp_native_register_entry(a.init_code, start_overlay, "scrn_scaleout: capture screen") ||
        !gsp_native_register_entry(a.draw_code, continue_overlay, "scrn_scale: draw screen")) {
        error = "cannot register scrn_scaleout";
        return false;
    }
    return true;
}
} // namespace wwf::game

// DISPLAY.ASM scrn_scaleout (JSRP): the screen scaled out by the display code (dcode_p) a tick at a time, the
// ground and display type off meanwhile.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t halt, dtype, gndstat, scale, init_code, dcode, sky, prcslp, wake;
} a;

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
} // namespace

bool register_screen_scale(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    a = {s("HALT"), s("dtype"), s("gndstat"), s("scrnscl"), s("__blk271#initcode"), s("dcode_p"), s("IRQSKYE"),
         s("PRCSLP"), s("DISPLAY::__blk271.lp.wake")};
    const auto entry = s("scrn_scaleout");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry, 1, scale_out, "scrn_scaleout") ||
        !gsp_native_register(a.wake, 1, scale_tick, "scrn_scaleout #lp")) {
        error = "cannot register scrn_scaleout";
        return false;
    }
    return true;
}
} // namespace wwf::game

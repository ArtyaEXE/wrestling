// SELECT.ASM: countdown during wrestler selection and the digit displayed in its last seconds.
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleeper, end, status, old_status, expired, timer_wake, digit_wake;
    uint32_t initial_digit, white, digits, sound;
} clock_data;

native::Probe timer_tick("select timer: a tick"), digit_tick("select timer digit: a tick"),
              new_digit("select timer digit: a new digit"), end_digit("select timer digit: time out");

int start_clock(gsp_t *c)
{
    c->r[A9] = 15 * eq::display::TSEC;
    c->r[A8] = rd_word(c, clock_data.status);
    GSP_NZ(c, c->r[A8]);
    c->v = 0;
    return sleep(c, clock_data.sleeper, 1, clock_data.timer_wake);
}

int tick_clock(gsp_t *c)
{
    native::hit(timer_tick);
    c->r[A14] = rd_word(c, clock_data.status);
    if (gsp_sub(c, c->r[A8], c->r[A14], 0)) return start_clock(c);
    if (--c->r[A9]) return sleep(c, clock_data.sleeper, 1, clock_data.timer_wake);
    c->r[A0] = rd_word(c, clock_data.old_status);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (c->r[A0]) return start_clock(c);
    c->r[A14] = 1;
    wr_word(c, clock_data.expired, 1);
    return die(c, clock_data.end);
}

void set_visibility(gsp_t *c, bool visible)
{
    const auto address = c->r[A8] + eq::display::OYPOS;
    const auto y = rd_word(c, address);
    GSP_NZ(c, y);
    c->v = 0;
    c->r[A0] = visible ? y & ~0x400u : y | 0x400u;
    c->z = !c->r[A0];
    wr_word(c, address, c->r[A0]);
}

bool clock_sound(gsp_t *c)
{
    c->r[A0] = 0x0a;
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    return call(c, clock_data.sound); // TODO(sound): direct triple_sound.
}

int start_digits(gsp_t *c)
{
    if (!call_cpp<begin_palette_object>(c, {{A0, 203u << 16}, {A1, 232u << 16}, {A2, clock_data.initial_digit},
            {A3, 304}, {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL}, {A5, 0}, {A6, 0}, {A7, 0},
            {B0, clock_data.white}})) return 1;
    c->r[A11] = 4;
    set_visibility(c, false);
    return sleep(c, clock_data.sleeper, 1, clock_data.digit_wake);
}

int tick_digits(gsp_t *c)
{
    native::hit(digit_tick);
    if (rd_word(c, clock_data.expired)) {
        native::hit(end_digit);
        set_visibility(c, false);
        return die(c, clock_data.end);
    }
    if (rd_word(c, clock_data.old_status)) {
        set_visibility(c, false);
    } else {
        const auto digit = gsp_srl(c, rd_word(c, c->r[A10] + eq::mproc::PA9), 6);
        if (gsp_sub(c, c->r[A11], digit, 0)) {
            gsp_sub(c, digit, 6, 0);
            if (digit >= 6) {
                set_visibility(c, false);
            } else {
                native::hit(new_digit);
                c->r[A11] = digit;
                const auto offset = gsp_add(c, clock_data.digits, digit * 32, 0);
                if (!call_cpp<change_image>(c, {{A0, rd_long(c, offset)},
                                               {A1, rd_word(c, c->r[A8] + eq::display::OCTRL)}})) return 1;
                set_visibility(c, true);
                c->r[A14] = c->r[A11];
                if (!call_cpp<clock_sound>(c)) return 1;
            }
        }
    }
    return sleep(c, clock_data.sleeper, 1, clock_data.digit_wake);
}
} // namespace

bool register_select_clock(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    clock_data = {s("PRCSLP"), s("SUCIDE"), s("PSTATUS"), s("OLD_PSTATUS"), s("time_out"),
                  s("SELECT::__blk355.waitloop.wake"), s("SELECT::__blk355.loop.wake"),
                  s("FNT9_5"), s("FNT9WHT_P"), s("digits_tbl"), s("triple_sound")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("select_clock"), start_clock}, {clock_data.timer_wake, tick_clock},
        {s("clock_digits"), start_digits}, {clock_data.digit_wake, tick_digits},
        {s("obj_off"), [](gsp_t *c) { set_visibility(c, false); return returns(c); }},
        {s("setup_clock_sound"), [](gsp_t *c) { return clock_sound(c) ? returns(c) : 1; }}
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries) {
        if (!gsp_native_register(address, 1, fn, "select: clock and digits")) {
            error = "cannot register selection clock";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

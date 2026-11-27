// SELECT.ASM: countdown during wrestler selection and the digit displayed in its last seconds.
#include "game/sound_effects.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleeper, end, status, old_status, expired, timer_wake, digit_wake;
    uint32_t initial_digit, white, digits;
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
    return call_cpp<play_sound_effect>(c);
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

struct {
    uint32_t rumble_loss, cursors, active, exit_screen, audit, credits, image, nine, wake;
} buyin;
constexpr auto kPlayer = eq::mproc::PDATA + 16;
constexpr uint32_t kResetLimit = 25, kSecond = 2 * eq::display::TSEC;
native::Probe continue_tick("select: join countdown: a tick"),
              continue_event("select: join countdown: an input, credits or a second");

int wait_for_continue(gsp_t *c)
{
    // MPROC saves A8-A11. The countdown keeps the observed credits and reset limit on its process stack.
    c->r[A12] -= 64;
    wr_long(c, c->r[A12], c->r[A7]);
    wr_long(c, c->r[A12] + 32, c->r[A6]);
    return sleep(c, clock_data.sleeper, 1, buyin.wake);
}

int show_continue_digit(gsp_t *c)
{
    if (!call(c, buyin.credits)) return 1; // TODO(cmos): direct GET_CREDITS.
    gsp_push(c, c->r[A0]);
    gsp_push(c, c->r[A7]);
    const auto player = rd_word(c, c->r[A13] + kPlayer);
    c->r[A10] = player;
    const auto id = gsp_add(c, eq::game::TYPTEXT | eq::game::SUBOVRHED, player, 0);
    if (!call_cpp<begin_palette_object>(c, {{A0, (player ? 320u : 80u) << 16}, {A1, 208u << 16},
            {A2, buyin.nine}, {A3, 304}, {A4, eq::sys::DMAWNZ | eq::display::M_SCRNREL},
            {A5, id}, {A6, 0}, {A7, 0}, {B0, clock_data.white}})) return 1;
    c->r[A7] = gsp_pop(c);
    c->r[A6] = gsp_pop(c);
    c->r[A9] = rd_word(c, clock_data.status);
    c->r[A10] = kSecond;
    c->r[A11] = 9;
    GSP_NZ(c, c->r[A11]);
    c->v = 0;
    return wait_for_continue(c);
}

int start_continue(gsp_t *c)
{
    if (rd_word(c, buyin.rumble_loss))
        wr_word(c, buyin.cursors, gsp_add(c, rd_word(c, buyin.cursors), 1, 0));
    wr_word(c, c->r[A13] + kPlayer, c->r[A10]);
    if (!call(c, buyin.audit, {{A0, eq::audit::AUD_CONTOFF}})) return 1; // TODO(audit): direct AUD1.
    c->r[A7] = kResetLimit;
    return show_continue_digit(c);
}

int reset_continue(gsp_t *c, uint32_t resets)
{
    c->r[A7] = resets;
    if (!call_cpp<remove_foreground_object>(c, {{A0, c->r[A8]}})) return 1;
    return show_continue_digit(c);
}

int finish_continue(gsp_t *c, bool joined)
{
    const auto loss = rd_word(c, buyin.rumble_loss);
    auto remaining = loss;
    uint32_t pending = 0;
    if (loss) {
        const auto player = rd_word(c, c->r[A13] + kPlayer);
        pending = rd_word(c, clock_data.old_status) & ~(player + 1);
        remaining = gsp_sub(c, rd_word(c, buyin.cursors), 1, 0);
        wr_word(c, buyin.cursors, remaining);
    }
    wr_word(c, clock_data.old_status, pending);
    c->r[A14] = remaining;
    GSP_NZ(c, remaining);
    c->v = 0;
    if (joined) {
        if (loss) {
            if (!remaining) wr_word(c, buyin.active, 0);
            wr_word(c, buyin.rumble_loss, 0);
        }
        c->r[A14] = 0;
        c->r[A0] = pending;
    } else {
        c->r[A0] = !remaining;
    }
    c->z = 1;
    wr_word(c, buyin.exit_screen, c->r[A0]);
    return die(c, clock_data.end);
}

int next_continue_digit(gsp_t *c)
{
    c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);
    if (!c->r[A11]) return finish_continue(c, false);
    c->r[A10] = kSecond;
    const auto address = gsp_add(c, clock_data.digits, c->r[A11] * 32, 0);
    c->r[A14] = address;
    if (!call(c, buyin.image, {{A0, rd_long(c, address)}})) return 1; // TODO(cmos): direct civanic.
    c->r[A14] = c->r[A11];
    if (!call_cpp<clock_sound>(c)) return 1;
    return wait_for_continue(c);
}

bool start_pressed(gsp_t *c, uint32_t player)
{
    c->r[A0] = player;
    get_start_down(c);
    return c->r[A0] != 0;
}

int tick_continue(gsp_t *c)
{
    native::hit(continue_tick);
    c->r[A7] = rd_long(c, c->r[A12]);
    c->r[A6] = rd_long(c, c->r[A12] + 32);
    c->r[A12] += 64;
    const auto player = rd_word(c, c->r[A13] + kPlayer);
    c->r[A14] = rd_word(c, clock_data.status);
    c->r[A0] = player;
    if (c->r[A14] & (1u << (player & 31))) {
        native::hit(continue_event);
        return finish_continue(c, true);
    }
    if (!call(c, buyin.credits)) return 1;
    if (gsp_sub(c, c->r[A6], c->r[A0], 0)) {
        native::hit(continue_event);
        return reset_continue(c, kResetLimit);
    }
    if (c->r[A7] && (start_pressed(c, player) || start_pressed(c, player ^ 1u))) {
        native::hit(continue_event);
        return reset_continue(c, c->r[A7] - 1);
    }
    c->r[A0] = player;
    get_but_val_down(c);
    if (c->r[A0]) {
        native::hit(continue_event);
        c->r[A10] = 0;
        return next_continue_digit(c);
    }
    c->r[A0] = player;
    get_but_val_cur(c);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (c->r[A0]) {
        native::hit(continue_event);
        c->r[A10] = gsp_sub(c, c->r[A10], 20, 0);
        if (static_cast<int32_t>(c->r[A10]) > 0) return wait_for_continue(c);
    } else if (--c->r[A10]) {
        return wait_for_continue(c);
    }
    native::hit(continue_event);
    return next_continue_digit(c);
}
} // namespace

bool register_select_clock(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_object_lists(s);
    clock_data = {s("PRCSLP"), s("SUCIDE"), s("PSTATUS"), s("OLD_PSTATUS"), s("time_out"),
                  s("SELECT::__blk355.waitloop.wake"), s("SELECT::__blk355.loop.wake"),
                  s("FNT9_5"), s("FNT9WHT_P"), s("digits_tbl")};
    buyin = {s("rr_loss"), s("cursor_procs"), s("active_flag"), s("blow_out"), s("AUD1"), s("GET_CREDITS"),
             s("civanic"), s("FNT9_9"), s("SELECT::__blk370.loop.wake")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("select_clock"), start_clock}, {clock_data.timer_wake, tick_clock},
        {s("clock_digits"), start_digits}, {clock_data.digit_wake, tick_digits},
        {s("buyin_counter"), start_continue}, {buyin.wake, tick_continue}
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

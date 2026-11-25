// SELECT.ASM: position the frame and backing plate over the selected wrestler.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t slots, first_cursor; } selection;
constexpr uint32_t kHighlight = 0x100, kPlate = 0x120;
native::Probe overlap("select: player two shares player one's slot");

void set_position(gsp_t *c, uint32_t object, uint32_t x, uint32_t y)
{
    wr_word(c, object + eq::display::OXPOS, x);
    wr_word(c, object + eq::display::OYPOS, y);
}

int place_cursor(gsp_t *c)
{
    auto &r = c->r;
    native::push_regs(c, {A2, A3, A7, A8});
    r[A1] = gsp_add(c, r[A11] << 5, selection.slots, 0);
    r[A2] = rd_word(c, r[A1]);
    r[A1] += c->fs[0];
    r[A3] = rd_word(c, r[A1]);
    r[A7] = rd_long(c, r[A13] + kHighlight);
    r[A8] = rd_long(c, r[A13] + kPlate);
    set_position(c, r[A8], r[A2], r[A3]);
    if (native::mov(c, r[A10])) {
        const auto first = rd_long(c, selection.first_cursor);
        r[A8] = rd_word(c, first + eq::mproc::PA11);
        if (gsp_sub(c, r[A11], r[A8], 0) == 0) {
            native::hit(overlap);
            r[A2] += 2;
            r[A3] = gsp_add(c, r[A3], 2, 0);
        }
    }
    set_position(c, r[A7], r[A2], r[A3]);
    native::pop_regs(c, {A8, A7, A3, A2});
    return returns(c);
}
struct {
    uint32_t place, sleep, get_process, flash, start, stick, button_down, stick_down;
    uint32_t timeout, waiting, confirm, random_start, direction[4];
} controls;
constexpr uint32_t kLoop = 0xff971300u, kPlaced = 0xff971320u, kWake = 0xff9714a0u, kFlashMade = 0xff971600u;
constexpr uint32_t kCheckMode = 0xff971620u, kRandomDelay = 0xff971650u, kRandomMove = 0xff971670u;
constexpr uint32_t kManual = 0xff971a40u, kStartRead = 0xff971ad0u, kHeldRead = 0xff971b20u;
constexpr uint32_t kButtons = 0xff971b80u, kButtonRead = 0xff971c10u, kDebounce = 0xff971c40u, kStickRead = 0xff971cc0u;
constexpr uint32_t kDestination = 0x160, kFlashCounter = 0x2f0, kStartPosition = 0x40;
native::Probe cursorTick("select: cursor wait: a tick"), inputAction("select: cursor: an input or random select (the original)"),
              randomTick("select: random select: a tick between the cursor's moves");

int refresh_cursor(gsp_t *c)
{
    native::hit(cursorTick);
    return native::call_original(c, controls.place, kPlaced);
}

int flash_highlights(gsp_t *c)
{
    auto &r = c->r;
    for (auto field : {kPlate, kHighlight}) {
        r[A8] = rd_long(c, r[A13] + field);
        r[A14] = native::mov_ld(c, r[A8] + eq::display::OZPOS, 0);
        r[A14] ^= 1;
        c->z = r[A14] == 0;
        wr_word(c, r[A8] + eq::display::OZPOS, r[A14]);
    }
    for (auto reg : {A6, A7}) {
        r[A12] -= c->fs[1];
        gsp_st(c, r[A12], 1, r[reg]);
    }
    return sleep(c, controls.sleep, 1, kWake);
}

int dispatch_input(gsp_t *c, uint32_t target)
{
    native::hit(inputAction);
    return native::continue_original(c, target);
}

int read_controls(gsp_t *c, uint32_t reader, uint32_t ready)
{
    c->r[A0] = native::mov(c, c->r[A10]);
    return native::call_original(c, reader, ready);
}

int debounce(gsp_t *c)
{
    c->r[A6] = gsp_sub(c, c->r[A6], 1, 0);
    if (native::is_p(c)) return refresh_cursor(c);
    c->r[A6] = 0;
    return read_controls(c, controls.stick_down, kStickRead);
}

int direction_read(gsp_t *c)
{
    constexpr uint32_t masks[] = {2, 1, 4, 8}; // down, up, left, right, in that order
    for (unsigned i = 0; i < 4; ++i) {
        c->z = !(c->r[A0] & masks[i]);
        if (!c->z) return dispatch_input(c, controls.direction[i]);
    }
    return refresh_cursor(c);
}

int check_buttons(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, controls.waiting, 0);
    if (native::is_p(c)) return debounce(c);
    return read_controls(c, controls.button_down, kButtonRead);
}

int stick_held(gsp_t *c)
{
    c->z = !(c->r[A0] & 1);
    if (!c->z) {
        c->r[A14] = rd_word(c, c->r[A9] + kStartPosition);
        if (!gsp_sub(c, c->r[A14], c->r[A11], 0)) return dispatch_input(c, controls.random_start);
    }
    return check_buttons(c);
}

int manual_selection(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, controls.timeout, 0);
    if (c->r[A14]) return dispatch_input(c, controls.confirm);
    return read_controls(c, controls.start, kStartRead);
}

int random_delay(gsp_t *c)
{
    native::hit(randomTick);
    return --c->r[A6] ? refresh_cursor(c) : dispatch_input(c, kRandomMove);
}

int selection_mode(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, c->r[A13] + kDestination, 0);
    return c->n ? manual_selection(c) : random_delay(c);
}

int cursor_wake(gsp_t *c)
{
    auto &r = c->r;
    for (auto reg : {A7, A6}) {
        r[reg] = gsp_ld(c, r[A12], 1);
        r[A12] += c->fs[1];
    }
    const auto counter = r[A13] + kFlashCounter;
    r[A14] = gsp_sub(c, rd_word(c, counter), 1, 0);
    wr_word(c, counter, r[A14]);
    if (native::is_p(c)) return selection_mode(c);
    r[A14] = 8;
    wr_word(c, counter, r[A14]);
    native::push_regs(c, {A6, A7, A9});
    r[A9] = 0x202;
    r[A1] = 0;
    r[A7] = native::mov(c, controls.flash);
    return native::call_original(c, controls.get_process, kFlashMade);
}

} // namespace

bool register_select_cursor(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    selection = {s("crouton_pos_table"), s("kp_p1cursor")};
    const auto position = s("__blk260#place_cursor");
    controls = {position, s("PRCSLP"), s("GETPRC"), s("FLASHME"), s("get_start_cur"), s("get_stick_val_cur"),
                s("get_but_val_down"), s("get_stick_val_down"), s("time_out"), s("are_we_waiting_f"), s("__blk260#but_hit"),
                s("__blk260#begin_random_select"), {s("__blk260#stick_down"), s("__blk260#stick_up"),
                                                   s("__blk260#stick_left"), s("__blk260#stick_right")}};
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> events[] = {
        {kLoop, refresh_cursor}, {kPlaced, flash_highlights}, {kWake, cursor_wake},
        {kFlashMade, [](gsp_t *c){ native::pop_regs(c, {A9, A7, A6}); return selection_mode(c); }},
        {kCheckMode, selection_mode}, {kRandomDelay, random_delay}, {kManual, manual_selection},
        {kStartRead, [](gsp_t *c){ return c->z ? check_buttons(c) : read_controls(c, controls.stick, kHeldRead); }},
        {kHeldRead, stick_held}, {kButtons, check_buttons},
        {kButtonRead, [](gsp_t *c){ return native::mov(c, c->r[A0]) ? dispatch_input(c, controls.confirm) : debounce(c); }},
        {kDebounce, debounce}, {kStickRead, direction_read}
    };
    for (const auto &[addr, fn] : events) {
        if (!gsp_native_register(addr, 1, fn, "select: cursor input")) {
            error = "cannot register wrestler select input";
            return false;
        }
    }
    if (!gsp_native_register(position, 1, place_cursor, "select: place cursor")) {
        error = "cannot register wrestler select cursor";
        return false;
    }
    return true;
}
} // namespace wwf::game

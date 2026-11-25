// HSTD.ASM: countdown and input polling while a player enters initials.
#include "game/game.h"

namespace wwf::game {
namespace {
struct { uint32_t sleep, buttons, stick, done; } initials;
constexpr int kShowTimer = B0 + 1, kDigit = B0 + 3, kTimeLeft = B0 + 5;
constexpr uint32_t kWake = 0xff960620u, kButtonRead = 0xff9606b0u, kStickRead = 0xff960a10u;
constexpr uint32_t kTimer = 0xff9600a0u, kPress = 0xff9606d0u, kMove = 0xff960a30u, kRepeat = 0xff960ad0u;
native::Probe idle("initials entry: an idle tick"), action("initials entry: timer / input (the original)");

int advance(gsp_t *c, uint32_t target)
{
    native::hit(action);
    return native::continue_original(c, target);
}
int wait_tick(gsp_t *c)
{
    native::hit(idle);
    auto &r = c->r;
    r[kTimeLeft] = gsp_sub(c, r[kTimeLeft], 1, 0);
    if (c->z) return advance(c, initials.done);
    r[A2] = r[kDigit];
    r[A0] = native::mov(c, r[kTimeLeft]);
    for (auto reg : {A0, A2, A4, A5, A6}) {
        r[A12] -= 32;
        wr_long(c, r[A12], r[reg]);
    }
    return sleep(c, initials.sleep, 1, kWake);
}
int check_time(gsp_t *c)
{
    c->r[kShowTimer] = 1;
    gsp_sub(c, c->r[kTimeLeft], 750, 0);
    return native::is_gt(c) ? wait_tick(c) : advance(c, kTimer);
}
int read_player(gsp_t *c, uint32_t reader, uint32_t ready)
{
    c->r[A0] = native::mov_ld(c, c->r[A13] + 0x140, 0);
    return native::call_original(c, reader, ready);
}
int wake(gsp_t *c)
{
    auto &r = c->r;
    for (auto reg : {A6, A5, A4, A2, A0}) {
        r[reg] = rd_long(c, r[A12]);
        r[A12] += 32;
    }
    r[kTimeLeft] = r[A0];
    r[kDigit] = r[A2];
    return read_player(c, initials.buttons, kButtonRead);
}
int check_stick(gsp_t *c)
{
    c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);
    return native::is_p(c) ? check_time(c) : read_player(c, initials.stick, kStickRead);
}
int check_repeat(gsp_t *c)
{
    c->r[A10] = gsp_sub(c, c->r[A10], 1, 0);
    return c->z ? advance(c, kRepeat) : check_time(c);
}
} // namespace

bool register_initials_entry(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    initials = {s("PRCSLP"), s("get_but_val_down"), s("get_stick_val_down"), s("__blk301#done2")};
    const std::pair<uint32_t, gsp_native_fn> events[] = {
        {s("__blk301#loop"), check_time}, {s("no_need_for_timer"), wait_tick}, {kWake, wake},
        {kButtonRead, [](gsp_t *c){ return native::mov(c, c->r[A0]) ? advance(c, kPress) : check_stick(c); }},
        {s("__blk301#stick_check"), check_stick},
        {kStickRead, [](gsp_t *c){ return native::mov(c, c->r[A0]) ? advance(c, kMove) : check_repeat(c); }},
        {s("__blk301#no_new_stick"), check_repeat}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : events) {
        if (!gsp_native_register(addr, 1, fn, "high score: initials input")) {
            error = "cannot register high-score initials input";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

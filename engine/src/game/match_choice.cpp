// PROGRESS.ASM ind_select: both players choose head-to-head or cooperative play.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t selected[2], position, highlight, sleep, buttons, sticks, create, flash;
} choice;

constexpr uint32_t kWait = 0xff9b7bf0u, kPosition = 0xff9b7d30u, kPositioned = 0xff9b7d50u;
constexpr uint32_t kHighlight = 0xff9b7dc0u, kHighlighted = 0xff9b7de0u, kWake = 0xff9b7e30u;
constexpr uint32_t kButton[] = {0xff9b7eb0u, 0xff9b80c0u}, kCreated[] = {0xff9b7fc0u, 0xff9b81d0u};
constexpr uint32_t kStick[] = {0xff9b8020u, 0xff9b8230u}, kPlayerTwo = 0xff9b8040u, kTickDone = 0xff9b8250u;
native::Probe update("get ready: 2 player question: a tick");

int finish_choice(gsp_t *c)
{
    c->r[A9] = gsp_sub(c, c->r[A9], 3, 0) == 0 ? 1 : 0;
    c->r[A10] = native::mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    c->r[A8] = native::mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    const auto parent = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = choice.flash; // address after the returning EXGPC
    return return_from_independent_choice(c, parent);
}

int position_cursors(gsp_t *c)
{
    native::hit(update);
    return native::call_original(c, choice.position, kPositioned);
}

int check_selections(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, choice.selected[0], 0);
    c->r[A1] = gsp_sll(c, native::mov_ld(c, choice.selected[1], 0), 1);
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    if (!c->z) {
        if (gsp_sub(c, c->r[A0], 3, 0) == 0 || (c->r[A0] & ~c->r[A9] & 3u)) return finish_choice(c);
        // The final BTST checks player two's choice if confirmed, otherwise his confirmation bit.
        c->z = (c->r[A0] & 2u) == 0;
    }
    return position_cursors(c);
}

int start_choice(gsp_t *c)
{
    for (const auto reg : {A8, A10}) {
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[reg]);
    }
    c->r[A9] = 0;
    for (auto addr : choice.selected) gsp_st(c, addr, 0, 0);
    c->r[A11] = native::mov(c, 5 * eq::display::TSEC);
    return check_selections(c);
}

int highlight_mode(gsp_t *c)
{
    return native::call_original(c, choice.highlight, kHighlighted);
}

int cursors_positioned(gsp_t *c)
{
    c->r[A10] = native::mov(c, c->r[A9]);
    c->r[A9] = gsp_sub(c, c->r[A9], 3, 0) == 0 ? 1 : 0;
    c->z = 1;
    return highlight_mode(c);
}

int after_highlight(gsp_t *c)
{
    c->r[A9] = native::mov(c, c->r[A10]);
    return sleep(c, choice.sleep, 1, kWake);
}

int tick_done(gsp_t *c)
{
    return --c->r[A11] ? check_selections(c) : finish_choice(c);
}

template<unsigned Player>
int read_player(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, choice.selected[Player], 0);
    if (c->r[A0]) {
        if constexpr (Player == 0) return read_player<1>(c);
        return tick_done(c);
    }
    c->r[A0] = Player;
    return native::call_original(c, choice.buttons, kButton[Player]);
}

template<unsigned Player>
int after_button(gsp_t *c)
{
    c->r[A0] = native::mov(c, c->r[A0]) ? 1u : 0u;
    gsp_st(c, choice.selected[Player], 0, c->r[A0]);
    native::push_l(c, c->r[A10]);
    native::push_l(c, c->r[A11]);
    c->r[A11] = Player;
    c->r[A10] = c->r[A0];
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, choice.flash);
    return native::call_original(c, choice.create, kCreated[Player]);
}

template<unsigned Player>
int after_flash_created(gsp_t *c)
{
    c->r[A11] = native::pop_l(c);
    c->r[A10] = native::pop_l(c);
    c->r[A0] = Player;
    if constexpr (Player == 0) c->z = 1;
    return native::call_original(c, choice.sticks, kStick[Player]);
}

template<unsigned Player>
int after_player_stick(gsp_t *c)
{
    const auto stick = native::mov(c, c->r[A0]);
    constexpr auto mask = 1u << Player;
    if (stick & 1u) c->r[A9] &= ~mask;
    else if (stick & 2u) c->r[A9] |= mask;
    if constexpr (Player == 0) return read_player<1>(c);
    // Any nonzero input from player two starts the next tick without consuming a timer count.
    return stick ? check_selections(c) : tick_done(c);
}
} // namespace

int start_independent_choice(gsp_t *c) { return start_choice(c); }

bool register_match_choice(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    choice = {{s("p1sel"), s("p2sel")}, s("set_pcurs_pos"), s("hilight"), s("PRCSLP"), s("get_but_val_cur"),
              s("get_stick_val_cur"), s("GETPRC"), s("flash_pcurs")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("ind_select"), start_choice, "ind_select"}, {kWait, check_selections, "ind_select: confirmations"},
        {kPosition, position_cursors, "ind_select: cursors"}, {kPositioned, cursors_positioned, "ind_select: displayed choice"},
        {kHighlight, highlight_mode, "ind_select: highlight"}, {kHighlighted, after_highlight, "ind_select: sleep"},
        {kWake, read_player<0>, "ind_select: first player"}, {kPlayerTwo, read_player<1>, "ind_select: second player"},
        {kButton[0], after_button<0>, "ind_select: first buttons"}, {kButton[1], after_button<1>, "ind_select: second buttons"},
        {kCreated[0], after_flash_created<0>, "ind_select: first stick"}, {kCreated[1], after_flash_created<1>, "ind_select: second stick"},
        {kStick[0], after_player_stick<0>, "ind_select: first direction"}, {kStick[1], after_player_stick<1>, "ind_select: second direction"},
        {kTickDone, tick_done, "ind_select: timer"}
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

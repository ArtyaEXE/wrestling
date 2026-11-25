// PROGRESS.ASM: the ladder's horizontal scroll and wrestler animations.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t x, temp_speed, processes, standing, start_pair, legs, torso, buttons;
} ladder;
constexpr uint32_t kAfterLegs = 0xff9bc9d0u, kAfterTorso = 0xff9bca20u,
                   kAfterStanding = 0xff9bb1d0u, kAfterButtons = 0xff9bb220u;
using native::hit;
using native::Probe;
Probe anim_pair("start_them_doing_stuff"), slowing("SET_SCROLL_SPEED: slowing down"),
    cruising("SET_SCROLL_SPEED: cruising"), button_down("SET_SCROLL_SPEED: button down");

int start_pair(gsp_t *c)
{
    hit(anim_pair);
    auto &r = c->r;
    gsp_st(c, r[A13] + eq::plyr::ANI_SPEED, 0, 0x100);
    const uint32_t wrestler = rd_word(c, r[A13] + eq::plyr::WRESTLERNUM);
    r[A1] = gsp_add(c, wrestler << 6, r[A2], 0);
    r[A0] = native::mov_ld(c, r[A1], 1);
    r[A1] += c->fs[1];
    native::push_l(c, r[A1]);  // The first animation call can overwrite the cursor to the torso script.
    return native::call_original(c, ladder.legs, kAfterLegs);
}

int start_torso(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = native::pop_l(c);
    r[A0] = native::mov_ld(c, r[A1], 1);
    r[A1] += c->fs[1];
    return native::call_original(c, ladder.torso, kAfterTorso);
}

int read_scroll_buttons(gsp_t *c)
{
    c->r[A5] = native::mov(c, c->r[A9]);
    return native::call_original(c, ladder.buttons, kAfterButtons);
}

int restore_process(gsp_t *c)
{
    c->r[A13] = native::pop_l(c);
    return read_scroll_buttons(c);
}

int set_scroll_speed(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t ticks = r[A8];
    r[A0] = ticks;
    gsp_sub(c, ticks, 16, 0);
    if (native::is_gt(c)) {
        hit(cruising);
        return read_scroll_buttons(c);
    }

    hit(slowing);
    const uint32_t magnitude = static_cast<int32_t>(ticks) < 0 ? 0u - ticks : ticks;
    const uint32_t half_pixels = (16u - magnitude) >> 2;
    r[A9] = gsp_sub(c, 4u << 16, half_pixels << 15, 0);
    r[A0] = 0;
    gsp_st(c, ladder.temp_speed, 1, 0);
    native::push_l(c, r[A13]);
    r[A13] = gsp_ld(c, ladder.processes, 1);
    r[A2] = native::mov(c, ladder.standing);
    return native::call_original(c, ladder.start_pair, kAfterStanding);
}

int scroll_after_buttons(gsp_t *c)
{
    auto &r = c->r;
    if (!c->z) {
        hit(button_down);
        r[A5] <<= 1;
        --r[A8];
    }
    r[A4] = gsp_add(c, gsp_ld(c, ladder.x, 1), r[A5], 0);
    gsp_st(c, ladder.x, 1, r[A4]);
    return returns(c);
}
}  // namespace

bool register_ladder_scroll(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    ladder = {s("WORLDTLX"), s("TEMP_SPEED"), s("process_ptrs"), s("standing_addr"), s("start_them_doing_stuff"),
              s("change_anim1a"), s("change_anim2a"), s("get_all_buttons_cur2")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {ladder.start_pair, start_pair, "start_them_doing_stuff"}, {kAfterLegs, start_torso, "start_them: torso"},
        {s("SET_SCROLL_SPEED"), set_scroll_speed, "SET_SCROLL_SPEED"},
        {kAfterStanding, restore_process, "SET_SCROLL_SPEED: restore process"},
        {kAfterButtons, scroll_after_buttons, "SET_SCROLL_SPEED: buttons"}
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
}  // namespace wwf::game

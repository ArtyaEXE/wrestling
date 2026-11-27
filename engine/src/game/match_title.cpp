// LIFEBAR.ASM: the match title alternates red and white while the announcer introduces the match.
#include "game/palette.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t objects, red, white, sleep, die, start_wake, red_wake, white_wake; } title;
native::Probe painted("blink_font: match title text"), skipped("blink_font: unrelated object"),
              finished("blink_font: last white phase");

int show_title_color(gsp_t *c, bool red)
{
    auto &r = c->r;
    r[A0] = native::mov(c, red ? title.red : title.white);
    if (!call_cpp<get_foreground_palette>(c)) return 1;
    constexpr auto text = eq::game::CLSNEUT | eq::game::TYPTEXT | eq::game::SUBMES1;
    r[A11] = title.objects;
    for (;;) {
        r[A8] = native::mov_ld(c, r[A11], 1);
        r[A11] += c->fs[1];
        if (!r[A8]) break;
        r[A14] = rd_word(c, r[A8] + eq::display::OID);
        if (!gsp_sub(c, r[A14], text, 0)) {
            native::hit(painted);
            gsp_st(c, r[A8] + eq::display::OPAL, 0, r[A0]);
        } else native::hit(skipped);
    }
    return sleep(c, title.sleep, red ? 4 : 7, red ? title.red_wake : title.white_wake);
}

int begin_blinks(gsp_t *c)
{
    c->r[A10] = native::mov(c, 20);
    return show_title_color(c, true);
}

int next_blink(gsp_t *c)
{
    if (--c->r[A10]) return show_title_color(c, true);
    native::hit(finished);
    return die(c, title.die);
}
} // namespace

bool register_match_title(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_allocation(s);
    title = {s("ram_lst"), s("WSF_R_P"), s("WSF_W_P"), s("PRCSLP"), s("SUCIDE"), s("LIFEBAR::blink_font.wake"),
             s("LIFEBAR::__blk375.x2.wake"), s("LIFEBAR::__blk375.x3.wake")};
    const auto blink = s("blink_font");
    if (!error.empty()) return false;
    if (!gsp_native_register(blink, 1, [](gsp_t *c){ return sleep(c, title.sleep, 2, title.start_wake); }, "blink_font") ||
        !gsp_native_register(title.start_wake, 1, begin_blinks, "blink_font: start") ||
        !gsp_native_register(title.red_wake, 1, [](gsp_t *c){ return show_title_color(c, false); }, "blink_font: white") ||
        !gsp_native_register(title.white_wake, 1, next_blink, "blink_font: next cycle")) {
        error = "cannot register match title color process";
        return false;
    }
    return true;
}
} // namespace wwf::game

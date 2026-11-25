// SELECT.ASM: alternate the palettes of the two messages on the wrestler select screen.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t lookup, red, white, objects, sleep; } screen;
struct Phase {
    uint32_t start, red_ready, white_ready, next, palette, first_id, second_id, paint, wait, wake;
    unsigned ticks;
};
constexpr Phase red{0xff972190u, 0xff9721f0u, 0xff972260u, 0xff972290u, 0xff9722b0u,
                    0xff9722f0u, 0xff972340u, 0xff972370u, 0xff9723a0u, 0xff9723e0u, 4};
constexpr Phase white{0xff9723e0u, 0xff972440u, 0xff9724b0u, 0xff9724e0u, 0xff972500u,
                      0xff972540u, 0xff972590u, 0xff9725c0u, 0xff9725f0u, 0xff972630u, 7};
native::Probe switched("blink_rndper: a message switched");
constexpr auto message1 = eq::game::TYPTEXT | eq::game::SUBMES1, message2 = eq::game::TYPTEXT | eq::game::SUBMES2;

template<const Phase &phase> struct Blink {
    static constexpr bool to_red = phase.start == red.start;
    static int start(gsp_t *c) {
        c->r[A0] = native::mov(c, screen.red);
        return native::call_original(c, screen.lookup, phase.red_ready);
    }
    static int red_ready(gsp_t *c) {
        c->r[A9] = c->r[A0];
        c->r[A0] = native::mov(c, screen.white);
        return native::call_original(c, screen.lookup, phase.white_ready);
    }
    static int wait(gsp_t *c) { return sleep(c, screen.sleep, phase.ticks, phase.wake); }
    static bool palette_matches(gsp_t *c) {
        c->r[A2] = rd_word(c, c->r[A14] + eq::display::OPAL);
        return gsp_sub(c, c->r[A2], c->r[to_red ? A0 : A9], 0) == 0;
    }
    static bool second_id(gsp_t *c) { return gsp_sub(c, c->r[A2], message2, 0) == 0; }
    static bool is_message(gsp_t *c) {
        c->r[A2] = rd_word(c, c->r[A14] + eq::display::OID);
        return !gsp_sub(c, c->r[A2], message1, 0) || second_id(c);
    }
    static void paint(gsp_t *c) {
        native::hit(switched);
        wr_word(c, c->r[A14] + eq::display::OPAL, c->r[to_red ? A9 : A0]);
    }
    static int scan(gsp_t *c) {
        while ((c->r[A14] = native::mov_ld(c, c->r[A14], 1)) != 0) {
            if (palette_matches(c) && is_message(c)) paint(c);
        }
        return wait(c);
    }
    static int white_ready(gsp_t *c) { c->r[A14] = screen.objects; return scan(c); }

    static bool install(std::string &error) {
        const std::pair<uint32_t, gsp_native_fn> entries[] = {
            {phase.start, start}, {phase.red_ready, red_ready}, {phase.white_ready, white_ready}, {phase.next, scan},
            {phase.palette, [](gsp_t *c){ if (palette_matches(c) && is_message(c)) paint(c); return scan(c); }},
            {phase.first_id, [](gsp_t *c){ if (is_message(c)) paint(c); return scan(c); }},
            {phase.second_id, [](gsp_t *c){ if (second_id(c)) paint(c); return scan(c); }},
            {phase.paint, [](gsp_t *c){ paint(c); return scan(c); }}, {phase.wait, wait}
        };
        for (const auto &[addr, fn] : entries) {
            if (!gsp_native_register(addr, 1, fn, "blink_rndper")) {
                error = "cannot register select message palette cycle";
                return false;
            }
        }
        return true;
    }
};
} // namespace

bool register_select_messages(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    screen = {s("pal_getf"), s("FNT9RED_P"), s("FNT9WHT_P"), s("OBJLST"), s("PRCSLP")};
    if (!error.empty() || !Blink<red>::install(error) || !Blink<white>::install(error)) return false;
    if (!gsp_native_register(white.wake, 1, Blink<red>::start, "blink_rndper: repeat")) {
        error = "cannot register select message palette restart";
        return false;
    }
    return true;
}
} // namespace wwf::game

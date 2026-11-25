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
} // namespace

bool register_select_cursor(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    selection = {s("crouton_pos_table"), s("kp_p1cursor")};
    const auto position = s("__blk260#place_cursor");
    if (!error.empty()) return false;
    if (!gsp_native_register(position, 1, place_cursor, "select: place cursor")) {
        error = "cannot register wrestler select cursor";
        return false;
    }
    return true;
}
} // namespace wwf::game

// LIFEBAR.ASM draws two decimal digits and a plate for each winning side.
#include "game/lifebar.h"
#include "game/objects.h"
#include "game/decimal.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct StreakSide {
    uint32_t count, plate, after_units, after_tens;
    unsigned units_x;
};
struct {
    StreakSide sides[2];
    uint32_t digits, handles, winner, players, after_delete[3];
} streak;
native::Probe left("win streak: left"), right("win streak: right"), clamp("win streak: clamp to 99"),
              skipped("win streak: winner inactive"), replaced("win streak: remove sprite");

bool make_digit(gsp_t *c, uint32_t caller)
{
    push_word(c, caller); // The allocator reports the calling instruction if it runs out of objects.
    if (!begin_object(c)) return false;
    pop_word(c);
    return true;
}

bool draw_side(gsp_t *c, unsigned player)
{
    const auto &side = streak.sides[player];
    native::hit(player ? right : left);
    auto &r = c->r;
    if (r[A0] > 99) {
        native::hit(clamp);
        r[A0] = 99;
    }
    c->c = 0;
    set_result_flags(c, r[A0] = pack_decimal(r[A0]));
    r[A9] = r[A0];
    r[A0] = gsp_add(c, (r[A0] & 15) * 32, streak.digits, 0);
    r[A2] = load_field(c, r[A0], 1);
    r[A0] = side.units_x << 16;
    r[A1] = 0x23u << 16;
    r[A3] = kLifebarNameZ;
    r[A4] = eq::sys::DMAWNZ | eq::display::M_3D | eq::display::M_SCRNREL;
    r[A5] = eq::game::CLSDEAD;
    set_result_flags(c, r[A5]);
    r[A6] = r[A7] = 0; c->z = 1;
    if (!make_digit(c, side.after_units)) return false;
    store_field(c, streak.handles, 1, r[A8]);
    if (player) r[A10] = r[A8];
    r[A9] = gsp_add(c, ((r[A9] >> 4) & 15) * 32, streak.digits, 0);
    r[A2] = load_field(c, r[A9], 1);
    r[A0] = (side.units_x - 7) << 16;
    r[A1] = 0x23u << 16;
    set_result_flags(c, r[A1]);
    if (!make_digit(c, side.after_tens)) return false;
    store_field(c, streak.handles + 32, 1, r[A8]);
    r[A0] = side.plate;
    set_result_flags(c, r[A0]);
    if (!call_cpp<begin_table_object>(c)) return false;
    store_field(c, streak.handles + 64, 1, r[A8]);
    return true;
}

bool draw_left(gsp_t *c) { return draw_side(c, 0); }
bool draw_right(gsp_t *c) { return draw_side(c, 1); }

} // namespace

bool replace_wins(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = rd_word(c, streak.winner);
    r[A0] = rd_word(c, streak.players);
    set_result_flags(c, r[A0]);
    r[A0] &= r[A1];
    const bool none = r[A0] == 0;
    c->z = none;
    if (none) { native::hit(skipped); return true; }

    for (unsigned i = 0; i < 3; ++i) {
        r[A0] = load_field(c, streak.handles + i*32, 1);
        set_result_flags(c, r[A0]);
        if (!r[A0]) continue;
        native::hit(replaced);
        push_word(c, streak.after_delete[i]);
        if (!delete_object(c, r[A0])) return false;
        pop_word(c);
    }
    r[A1] = gsp_sub(c, rd_word(c, streak.winner), 1, 0);
    const unsigned player = r[A1] != 0;
    r[A0] = rd_word(c, streak.sides[player].count);
    set_result_flags(c, r[A0]);
    save_register(c, r[A10]);
    if (!(player ? call_cpp<draw_right>(c) : call_cpp<draw_left>(c))) return false;
    r[A10] = restore_register(c);
    return true;
}
namespace {
template<bool (*Routine)(gsp_t *)>
int subroutine(gsp_t *c) { return Routine(c) ? returns(c) : 1; }
} // namespace

bool draw_win_streaks(gsp_t *c)
{
    for (unsigned player = 0; player < 2; ++player) {
        c->r[A0] = rd_word(c, streak.sides[player].count);
        set_result_flags(c, c->r[A0]);
        if (!c->r[A0]) continue;
        if (!(player ? call_cpp<draw_right>(c) : call_cpp<draw_left>(c))) return false;
    }
    return true;
}

void bind_win_streaks(const Symbols &s)
{
    bind_object_lists(s);
    streak = {{{s("p1winstreak"), s("lwin"), s("LIFEBAR::__blk365#maxok.after_beginobj.1"),
                s("LIFEBAR::__blk365#maxok.after_beginobj.2"), 0x3d},
               {s("p2winstreak"), s("rwin"), s("LIFEBAR::__blk365#maxok2.after_beginobj.1"),
                s("LIFEBAR::__blk365#maxok2.after_beginobj.2"), 0x175}},
              s("__blk365#f_t"), s("WINS_OBJ"), s("match_winner"), s("PSTATUS"),
              {s("LIFEBAR::replace_wins.after_delobj"), s("LIFEBAR::NO_WINS_1.after_delobj"),
               s("LIFEBAR::NO_WINS_2.after_delobj")}};
}

bool register_win_streaks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_win_streaks(s);
    const auto both = s("do_win_streaks"), first = s("streak_1"), second = s("streak_2"), replace = s("replace_wins");
    if (!error.empty()) return false;
    if (!register_native_entry(both,subroutine<draw_win_streaks>,"do_win_streaks") ||
        !register_native_entry(first,subroutine<draw_left>,"streak_1") ||
        !register_native_entry(second,subroutine<draw_right>,"streak_2") ||
        !register_native_entry(replace,subroutine<replace_wins>,"replace_wins")) {
        error = "cannot register win streaks";
        return false;
    }
    return true;
}
}

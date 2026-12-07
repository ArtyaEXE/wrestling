// HSTD.ASM builds the five pages shown during attract mode and after a match.
#include "game/integer_math.h"
#include "game/cmos.h"
#include "game/high_scores.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/text_render.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
using Table = ScoreTable;
struct Page {
    uint32_t title, origin, bank, audit, after;
};
struct {
    std::array<Page,5> page;
    uint32_t bar, shadow, judder, bad_audit, gold, blue, starting, copy, copy_streak;
    uint32_t sec, wins;
} scores;
native::Probe page_start("high scores: page title"), row("high scores: draw row"),
              highlighted("high scores: highlighted row"), column("high scores: second column");

bool scrolling(Table table) { return table == Table::intercontinental || table == Table::world; }

void move_value(gsp_t *c, unsigned reg, uint32_t value)
{
    c->r[reg] = value;
    GSP_NZ(c, value);
    c->v = 0;
}

bool title_art(gsp_t *c, const Page &page, bool scroll)
{
    native::hit(page_start);
    move_value(c, A2, page.title);
    if (!call_cpp<print_message>(c)) return false;
    for (bool shadow : {false,true}) {
        move_value(c, A5, eq::game::CLSNEUT);
        c->z = 1;
        if (!call_cpp<begin_object>(c, {{A0,(shadow ? 13u : 10u) << 16}, {A1,(shadow ? 30u : 21u) << 16},
                                        {A2,shadow ? scores.shadow : scores.bar}, {A3,0x1799},
                                        {A4,eq::sys::DMAWNZ}, {A6,0}, {A7,0}})) return false;
    }
    if (!scroll) {
        move_value(c, A0, eq::game::FLASH_PID);
        c->z = 0;
        if (!call_cpp<remove_masked_processes>(c, {{A1,~0u}})) return false;
    }
    move_value(c, A7, scores.judder);
    return create(c, eq::game::FLASH_PID, scores.judder);
}

bool draw_row(gsp_t *c, Table table, const Page &page)
{
    native::hit(row);
    const bool scroll = scrolling(table);
    c->r[A11] = scores.gold;
    move_value(c, A0, page.audit);
    c->r[A1] = read_game_counter(c, page.audit, scores.bad_audit);
    if (table == Table::tag)
        c->r[A1] = gsp_srl(c, gsp_add(c,c->r[A1],1,0),1);
    if (scroll) c->r[A5] = rd_word(c, scores.starting);
    gsp_sub(c, c->r[scroll ? A5 : A3], c->r[A1], 0);
    if (c->r[scroll ? A5 : A3] == c->r[A1]) {
        native::hit(highlighted);
        move_value(c, A11, scores.blue);
    }
    for (auto reg : {A3,A7,A8,A9,A10,A11}) push_word(c,c->r[reg]);
    move_value(c, A1, page.bank);
    if (!call_cpp<select_cmos_page>(c)) return false;
    move_value(c, A5, table == Table::streak ? scores.copy_streak : scores.copy);
    if (!scroll) {
        c->r[A2] = table == Table::streak ? scores.wins : scores.sec;
        c->r[A1] = (table == Table::streak ? 0x6au : table == Table::tag ? 0x118u : 0x82u) << 16;
        move_value(c, A6, table == Table::streak ? 80u : table == Table::tag ? 0x110u : 120u);
    }
    if (scroll) {
        if (!call_cpp<draw_championship_row>(c)) return false;
    } else if (table == Table::tag) {
        if (!call_cpp<draw_tag_score_row>(c)) return false;
    } else if (table == Table::pin) {
        if (!call_cpp<draw_pin_score_row>(c)) return false;
    } else if (!call_cpp<draw_streak_score_row>(c)) return false;
    for (auto reg : {A11,A10,A9,A8,A7,A3}) c->r[reg] = pop_word(c);
    return true;
}

bool draw_score_page(gsp_t *c, ScoreTable table);

template<Table Kind> int print_page(gsp_t *c)
{
    if (!draw_score_page(c, Kind)) return 1;
    set_program_counter(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
    c->r[A7] = scores.page[static_cast<unsigned>(Kind)].after;
    return 1;
}

bool draw_score_page(gsp_t *c, ScoreTable table)
{
    const auto &page = scores.page[static_cast<unsigned>(table)];
    const bool scroll = scrolling(table);
    if (scroll) push_word(c,c->r[A5]);
    if (!title_art(c, page, scroll)) return false;
    if (scroll) {
        c->r[A9] = pop_word(c);
        wr_word(c, scores.starting, c->r[A9]);
        c->r[A7] = eq::link::HS_SIZE;
        c->r[A9] = low_product(c, c->r[A9], c->r[A7]);
        c->r[A8] = page.origin + c->r[A9];
        c->r[A7] = 3;
        c->r[A9] = (42u << 16) | 8;
        c->r[A10] = (63u << 16) | 10;
    } else {
        c->r[A8] = page.origin + eq::link::HS_SIZE;
        c->r[A7] = table == Table::streak ? 18 : 9;
        c->r[A3] = 1;
        c->r[A9] = (40u << 16) | 8;
        c->r[A10] = (38u << 16) | (table == Table::streak ? 44 : 72);
    }
    for (;;) {
        if (!draw_row(c, table, page)) return false;
        if (scroll) {
            c->r[A5] = gsp_add(c, rd_word(c, scores.starting), 1, 0);
            wr_word(c, scores.starting, c->r[A5]);
        } else c->r[A3] = gsp_add(c, c->r[A3], 1, 0);
        c->r[A7] = gsp_sub(c, c->r[A7], 1, 0);
        if (!c->r[A7]) break;
        c->r[A8] = gsp_add(c, c->r[A8], eq::link::HS_SIZE * (table == Table::tag ? 2 : 1), 0);
        if (table == Table::streak && c->r[A7] == 9) {
            native::hit(column);
            c->r[A9] = (40u << 16) | 213;
            move_value(c, A10, (38u << 16) | 249);
        } else {
            const auto advance = (scroll ? 0x46u : 23u) << 16;
            c->r[A9] = gsp_add(c, c->r[A9], advance, 0);
            c->r[A10] = gsp_add(c, c->r[A10], advance, 0);
        }
    }
    return table != Table::intercontinental || (call_cpp<colour_cycle_blue>(c) && call_cpp<colour_cycle_ruby>(c));
}

} // namespace

bool show_score_page(gsp_t *c, ScoreTable table, uint32_t parent)
{
    push_process_return(c, parent);
    if (!draw_score_page(c, table)) return false;
    c->r[A12] += 32;
    c->r[A7] = scores.page[static_cast<unsigned>(table)].after;
    return true;
}

bool register_high_scores(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_score_rows(s);
    namespace L = eq::link;
    const auto judder = s("JUDDER_SHADOW");
    const auto inter_title = s("__blk191#hscore_mes2"), tag_title = s("tag_mes");
    const auto pin_title = s("__blk225#hscore_mes"), streak_title = s("__blk232#streak_mes");
    scores.page = {{
        {inter_title,L::INTER_TAB_ORIGIN,L::INTER_TAB_SELECT,eq::audit::AUD_INTER,inter_title},
        {s("__blk200#hscore_mes"),L::BEATEN_TAB_ORIGIN,L::BEATEN_TAB_SELECT,eq::audit::AUD_BEATEN,judder},
        {tag_title,L::TAG_TAB_ORIGIN,L::TAG_TAB_SELECT,eq::audit::AUD_TAG,tag_title},
        {pin_title,L::PIN_SPEED_TAB_ORIGIN,L::PIN_SPEED_TAB_SELECT,eq::audit::AUD_PINSPEED,pin_title},
        {streak_title,L::STREAK_TABLE_ORIGIN,L::STREAK_TABLE_SELECT,eq::audit::AUD_WINSTREAK,streak_title}
    }};
    scores.bar=s("MVEBAR_R"); scores.shadow=s("SHADOW01"); scores.judder=judder;
    scores.bad_audit=s("BAD_AUD");
    scores.gold=s("GOLD"); scores.blue=s("BLUE"); scores.starting=s("starting_num");
    scores.copy=s("special_copy"); scores.copy_streak=s("copy_string"); scores.sec=s("SEC"); scores.wins=s("WINS");
    const std::pair<uint32_t,gsp_native_fn> entries[]{
        {s("print_inter"),print_page<Table::intercontinental>}, {s("print_beaten"),print_page<Table::world>},
        {s("print_tag"),print_page<Table::tag>}, {s("print_hscores"),print_page<Table::pin>},
        {s("print_winstreaks"),print_page<Table::streak>}
    };
    if (!error.empty()) return false;
    for (auto [addr,fn] : entries) if (!register_native(addr,1,fn,"score table page")) {
        error = "cannot register high score pages";
        return false;
    }
    return true;
}
} // namespace wwf::game

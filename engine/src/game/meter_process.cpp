// LIFEBAR.ASM creates both sides of the HUD and updates them once per tick.
#include "game/fighter_motion.h"
#include "game/lifebar.h"
#include "game/cmos.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace L = eq::lifebar_asm;
struct {
    uint32_t meters, screen, match, players, opponents, roster, names, start_image, insert_image;
    uint32_t parts[2][4], frames[4], announcer, sleep, wake;
} hud;
native::Probe initialized("meters: initialize sprites"), tick("meters: tick"), away("meters: not the match screen"),
    left_message("meters: P1: coin message"), right_message("meters: P2: coin message"),
    left_name("meters: P1: the name"), right_name("meters: P2: the name"),
    repeat_right("meters: P2 repeats after press start");

bool update_name(gsp_t *c, unsigned side, bool &repeat)
{
    auto &r = c->r;
    r[A1] = hud.meters;
    if (side) r[A1] = gsp_add(c,r[A1],L::MD_SIZE,0);
    r[A0] = rd_word(c, hud.players);
    set_result_flags(c,r[A0]);
    const bool present = (r[A0] & (1u << side)) != 0;
    c->z = !present;
    if (present) return true;

    const auto counter = r[A13] + (side ? L::P2CNTR : L::P1CNTR);
    r[A0] = gsp_sub(c,rd_word(c,counter),1,0);
    store_field(c,counter,0,r[A0]);
    if (r[A0]) return true;
    const auto state = r[A13] + (side ? L::P2STATE : L::P1STATE);
    r[A0] = rd_word(c,state) ^ 1;
    store_field(c,state,0,r[A0]);
    const bool message = r[A0] != 0;
    r[A0] = message ? eq::display::TSEC : 4 * eq::display::TSEC;
    r[A14] = gsp_sub(c,rd_word(c,hud.opponents),1,0);
    if (!r[A14]) r[A0] = message ? gsp_sla(c,r[A0],1) : gsp_sra(c,r[A0],1);
    // Both halves in LIFEBAR store their new delay in P1CNTR.
    store_field(c,r[A13] + L::P1CNTR,0,r[A0]);
    const auto name_sprite = load_field(c,r[A1] + L::MD_NAME,1);
    if (message) {
        native::hit(side ? right_message : left_message);
        r[A8] = name_sprite;
        r[A0] = hud.start_image;
        set_result_flags(c,r[A0]);
        bool short_of_credits = false;
        if (!call_cpp<can_start_short>(c, {}, 1, &short_of_credits)) return false;
        if (short_of_credits) { r[A0] = hud.insert_image; set_result_flags(c,r[A0]); }
        else if (side) {
            // P2 branches to P1's image change and falls through to its own counter again.
            native::hit(repeat_right);
            repeat = true;
        }
    } else {
        native::hit(side ? right_name : left_name);
        const auto linked = rd_word(c,r[A1] + L::MD_LINK);
        const auto process = load_wrestler_at_slot(c, hud.roster + 32 * linked);
        const auto wrestler = fighter_word(c, process, FighterWord::character);
        r[A0] = load_field(c,gsp_add(c,wrestler * 32,hud.names,0),1);
        r[A8] = name_sprite;
        set_result_flags(c,r[A8]);
    }
    return call_cpp<replace_sprite_image>(c);
}

int update_meters(gsp_t *c)
{
    native::hit(tick);
    auto &r = c->r;
    r[A0] = 0; c->z = 1;
    for (;;) {
        r[A1] = load_field(c,hud.screen,1);
        if (gsp_sub(c,r[A1],hud.match,0)) { native::hit(away); break; }
        if (!call_cpp<advance_displayed_life>(c)) return 1;
        r[A0] = gsp_add(c,r[A0],1,0);
        if (!gsp_sub(c,r[A0],eq::game::NUM_WRES,0)) break;
    }
    r[A0] = 0; c->z = 1;
    if (!call_cpp<update_health_sprite>(c) || !call_cpp<update_health_sprite>(c,{{A0,1}})) return 1;
    bool repeat = false;
    if (!update_name(c,0,repeat)) return 1;
    do {
        repeat = false;
        if (!update_name(c,1,repeat)) return 1;
    } while (repeat);
    return sleep(c,hud.sleep,1,hud.wake);
}

bool create_part(gsp_t *c, uint32_t row)
{
    c->r[A0] = row;
    set_result_flags(c,row);
    return call_cpp<begin_table_object>(c);
}

int start_meters(gsp_t *c)
{
    native::hit(initialized);
    auto &r = c->r;
    save_register(c,r[A8]); save_register(c,r[A9]);
    if (!call_cpp<start_credit_panel>(c)) return 1;
    constexpr uint32_t fields[] = {L::MD_LIFE,L::MD_NAME,L::MD_LBAK,L::MD_COMBO};
    r[A1] = hud.meters;
    for (unsigned side = 0; side < 2; ++side) {
        if (side) r[A1] = gsp_add(c,r[A1],L::MD_SIZE,0);
        for (unsigned i = 0; i < 4; ++i) {
            if (!create_part(c,hud.parts[side][i])) return 1;
            store_field(c,r[A1] + fields[i],1,r[A8]);
        }
    }
    for (auto row : hud.frames) if (!create_part(c,row)) return 1;
    if (!call_cpp<draw_win_streaks>(c)) return 1;
    r[A9] = restore_register(c); r[A8] = restore_register(c);
    r[A0] = 0; r[A1] = r[A8]; set_result_flags(c,r[A1]);
    if (!call_cpp<rewire_meter>(c)) return 1;
    r[A0] = 1; r[A1] = r[A9]; set_result_flags(c,r[A1]);
    if (!call_cpp<rewire_meter>(c)) return 1;
    set_result_flags(c,hud.announcer);
    if (!create(c,eq::game::ANNC_PID,hud.announcer)) return 1;
    for (auto field : {L::P1CNTR,L::P2CNTR}) store_field(c,r[A13]+field,0,1);
    for (auto field : {L::P1STATE,L::P2STATE}) store_field(c,r[A13]+field,0,0);
    return update_meters(c);
}
} // namespace

bool register_meter_process(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_meter_display(s); bind_credit_panel(s); bind_win_streaks(s);
    hud = {s("meter_data"), s("WHICH_SCREEN"), s("DUMRETS"), s("PSTATUS"), s("NUM_OPPS"),
           s("process_ptrs"), s("LIFEBAR::name_tbl"), s("WF_START"), s("WF_INSERT"),
           {{s("lhlth1"),s("lname"),s("lframec"),s("lcombo")},
            {s("rhlth1"),s("rname"),s("rframec"),s("rcombo")}},
           {s("lframe"),s("lframeb"),s("rframe"),s("rframeb")}, s("announce_match"),
           s("PRCSLP"),s("LIFEBAR::__blk211.ok.wake")};
    const auto entry = s("meters");
    if (!error.empty()) return false;
    if (!register_native_entry(entry, start_meters,"meters") ||
        !register_native_entry(hud.wake, update_meters,"meters: wake")) {
        error = "cannot register meter process";
        return false;
    }
    return true;
}
}

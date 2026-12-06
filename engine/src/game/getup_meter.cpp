// WRESTLE2.ASM recovery meter: eligibility, two sprites and the offscreen/onscreen process.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/getup_meter.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace W = eq::wrestle2_asm;
namespace P = eq::plyr;
struct {
    uint32_t roster, rumble, enabled, opponents, green, left, right, hint, new_sprite_caller;
    uint32_t sleep, die, eligibility_wake, hidden_wake, visible_wake;
} meter;
native::Probe rumble_side("getup meter: right rumble player"), teammate("getup meter: human teammate"),
    denied("getup meter: drone disabled"), prepared("getup meter: created both sprites"),
    delay("getup meter: waiting offscreen"), blocked("getup meter: waiting for recovery"),
    fling("getup meter: low life fling"), shown("getup meter: moved onscreen"),
    scale("getup meter: raised starting time"), rescale("getup meter: increased display value"),
    hint("getup meter: spawned hint"), withdrawn("getup meter: start sliding offscreen");

void set_x(gsp_t *c, uint32_t distance)
{
    auto &r = c->r;
    constexpr auto center = 199u << 16;
    r[A14] = r[A13] + W::IPTR_FRAME;
    const auto frame = load_field(c,r[A14],1);
    const auto target = center + (r[A9] ? distance : 0u-distance);
    r[A0] = gsp_sra(c,gsp_sub(c,target,load_field(c,frame+eq::display::OXVAL,1),0),2);
    // The frame and green bar move by the same quarter-distance.
    for (r[A1]=2; r[A1]; --r[A1]) {
        r[A8] = load_field(c,r[A14],1); r[A14] += c->fs[1];
        r[A2] = gsp_add(c,load_field(c,r[A8]+eq::display::OXVAL,1),r[A0],0);
        store_field(c,r[A8]+eq::display::OXVAL,1,r[A2]);
    }
}

void update_bar(gsp_t *c)
{
    auto &r = c->r;
    const auto value = r[A13] + W::DISPLAY_VAL;
    r[A7] = (r[A7] + rd_word(c,value)) >> 1;
    store_field(c,value,0,r[A7]);
    r[A1] = W::GETUP_SIZE - r[A7];
    if (static_cast<int32_t>(r[A1]) < 0) r[A1] = 0;
    if (r[A1] > W::GETUP_SIZE) r[A1] = W::GETUP_SIZE;
    r[A8] = load_field(c,r[A13]+W::IPTR_GREEN,1);
    r[A2] = W::GETUP_SIZE-r[A1];
    store_field(c,r[A8]+eq::display::OSIZEY,0,r[A2]);
    r[A5] = rd_word(c,meter.green+eq::sys::ICTRL) >> 12;
    r[A3] = low_product(c, r[A1], r[A5]);
    r[A5] = rd_word(c, meter.green + eq::sys::ISIZEX);
    r[A3] = low_product(c, r[A3], r[A5]);
    r[A0] = gsp_add(c,load_field(c,meter.green+eq::sys::ISAG,1),r[A3],0);
    store_field(c,r[A8]+eq::display::OSAG,1,r[A0]);
}

void scale_time(gsp_t *c)
{
    c->r[A0] = W::GETUP_SIZE;
    c->r[A7] = low_product(c, c->r[A7], c->r[A0]);
    c->r[A7] = unsigned_quotient(c, c->r[A7], c->r[A11]);
}

int hide_meter(gsp_t *c);

int visible_tick(gsp_t *c)
{
    auto &r = c->r;
    { Frame call(c); set_x(c,W::ONSCR_X << 16); }
    r[A7] = fighter_word(c, r[A10], FighterWord::getup_time);
    gsp_sub(c,r[A7],r[A11],0);
    if (static_cast<int32_t>(r[A7]) > static_cast<int32_t>(r[A11])) { native::hit(scale); r[A11] = r[A7]; }
    scale_time(c);
    r[A0] = rd_word(c,r[A13]+W::DISPLAY_VAL);
    gsp_sub(c,r[A7],r[A0],0);
    if (static_cast<int32_t>(r[A7]) > static_cast<int32_t>(r[A0])) {
        native::hit(rescale);
        r[A11] = r[A7];
        scale_time(c);
    }
    r[A6] = gsp_sub(c,r[A6],1,0);
    if (!r[A6]) {
        r[A0] = fighter_word(c, r[A10], FighterWord::getup_time);
        r[A5] = gsp_sub(c,r[A5],r[A0],0);
        gsp_sub(c,r[A5],175,0);
        if (static_cast<int32_t>(r[A5]) <= 175) {
            native::hit(hint);
            for (int reg : {A2,A7,A9}) push_word(c,r[reg]);
            r[A9] = 2;
            set_result_flags(c,meter.hint);
            if (!create(c,0x4000u | eq::game::AWARD_PID,meter.hint)) return 1;
            for (int reg : {A9,A7,A2}) r[reg] = pop_word(c);
        }
    }
    save_register(c,r[A5]); save_register(c,r[A6]);
    { Frame call(c); update_bar(c); }
    r[A6] = restore_register(c); r[A5] = restore_register(c);
    set_result_flags(c,r[A7]);
    if (!r[A7]) return hide_meter(c);
    r[A0] = fighter_word(c, r[A10], FighterWord::mode);
    if (!gsp_sub(c,r[A0],P::MODE_DEAD,0)) return hide_meter(c);
    for (int reg : {A5,A6}) {
        r[A12] -= c->fs[1];
        store_field(c,r[A12],1,r[reg]);
    }
    return sleep(c,meter.sleep,1,meter.visible_wake);
}

int wake_visible(gsp_t *c)
{
    for (int reg : {A6,A5}) {
        c->r[reg] = load_field(c,c->r[A12],1);
        c->r[A12] += c->fs[1];
    }
    return visible_tick(c);
}

int show_meter(gsp_t *c)
{
    native::hit(shown);
    auto &r = c->r;
    r[A11] = r[A14];
    store_field(c,r[A13]+W::DISPLAY_VAL,0,W::GETUP_SIZE);
    r[A0] = 0xbdu;
    set_result_flags(c,r[A0]);
    if (!call_cpp<play_sound_effect>(c)) return 1;
    r[A6] = 120;
    r[A5] = fighter_word(c, r[A10], FighterWord::getup_time);
    return visible_tick(c);
}

int hidden_tick(gsp_t *c)
{
    auto &r = c->r;
    if (r[A11]) {
        native::hit(delay);
        r[A11] = gsp_sub(c,r[A11],1,0);
    } else {
        { Frame call(c); set_x(c,W::OFFSCR_X << 16); }
        r[A0] = load_field(c,r[A10]+P::WHOHITME,1);
        r[A14] = rd_word(c,r[A0]+P::COMBO_COUNT);
        if (!r[A14]) r[A14] = rd_word(c,r[A10]+P::DELAY_METER);
        set_result_flags(c,r[A14]);
        if (!r[A14]) {
            r[A14] = fighter_word(c, r[A10], FighterWord::mode);
            if (gsp_sub(c,r[A14],P::MODE_DEAD,0)) {
                const auto health = read_player_health(c, fighter_word(c, r[A10], FighterWord::roster_slot));
                gsp_sub(c, health, 20, 0);
                const bool low_life = static_cast<int32_t>(health) <= 20;
                r[A14] = fighter_word(c, r[A10], FighterWord::getup_time);
                if (low_life && !gsp_sub(c,r[A14],eq::game::FLUNG_TIME,0)) {
                    native::hit(fling);
                    return show_meter(c);
                }
                set_result_flags(c,r[A14]);
                if (r[A14]) return show_meter(c);
            }
        }
        native::hit(blocked);
    }
    return sleep(c,meter.sleep,1,meter.hidden_wake);
}

int hide_meter(gsp_t *c)
{
    native::hit(withdrawn);
    c->r[A0] = 18*60;
    store_field(c,c->r[A10]+P::DELAY_METER,0,c->r[A0]);
    c->r[A11] = 10;
    return hidden_tick(c);
}

bool eligible(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = fighter_word(c, r[A10], FighterWord::control_type);
    if (!gsp_sub(c,r[A14],P::PTYPE_PLAYER,0)) return true;
    r[A1] = meter.roster;
    r[A2] = fighter_word(c, r[A10], FighterWord::team);
    for (r[A0]=eq::game::NUM_WRES; r[A0]; --r[A0]) {
        r[A3] = load_wrestler_at_slot(c, r[A1]);
        r[A1] += c->fs[1];
        if (!r[A3] || !gsp_sub(c,r[A10],r[A3],0)) continue;
        r[A14] = fighter_word(c, r[A3], FighterWord::team);
        if (gsp_sub(c,r[A2],r[A14],0)) continue;
        r[A14] = fighter_word(c, r[A3], FighterWord::control_type);
        if (!gsp_sub(c,r[A14],P::PTYPE_PLAYER,0)) { native::hit(teammate); return false; }
    }
    r[A14] = rd_word(c,meter.enabled);
    set_result_flags(c,r[A14]);
    if (!r[A14]) return false;
    r[A1] = rd_word(c,meter.opponents);
    gsp_sub(c,r[A1],2,0);
    return static_cast<int32_t>(r[A1]) < 2;
}

bool make_part(gsp_t *c, uint32_t image, unsigned y, unsigned z)
{
    auto &r = c->r;
    Frame outer(c);
    r[A2] = image; r[A1] = y << 16; r[A3] = z;
    r[A0] = gsp_add(c,199u << 16,r[A10],0);
    r[A4] = eq::sys::DMAWNZ | eq::display::M_SCRNREL;
    set_result_flags(c,r[A4]);
    r[A5] = r[A6] = r[A7] = 0; c->z = 1;
    push_word(c,meter.new_sprite_caller);
    if (!begin_object(c)) return false;
    pop_word(c);
    return true;
}

int prepare_meter(gsp_t *c)
{
    auto &r = c->r;
    if (!eligible(c)) {
        native::hit(denied);
        r[A14] = 0; c->z = 1;
        store_field(c,r[A10]+P::METER_PROC,1,0);
        return die(c,meter.die);
    }
    native::hit(prepared);
    store_field(c,r[A13]+W::DISPLAY_VAL,0,0);
    r[A10] = W::OFFSCR_X << 16;
    if (!r[A9]) r[A10] = 1-r[A10];
    if (!make_part(c,meter.green,109,0x1801)) return 1;
    store_field(c,r[A13]+W::IPTR_GREEN,1,r[A8]);
    if (!make_part(c,r[A9] ? meter.right : meter.left,189,0x1800)) return 1;
    store_field(c,r[A13]+W::IPTR_FRAME,1,r[A8]);
    r[A1] = r[A11];
    { Frame call(c); get_process_ptr(c); }
    r[A10] = r[A0];
    store_field(c,r[A10]+P::METER_PROC,1,r[A13]);
    return hide_meter(c);
}

int start_meter(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c,meter.rumble);
    if (r[A14] && r[A10]==1) { native::hit(rumble_side); r[A9] = 1; }
    r[A11] = r[A1] = r[A10];
    { Frame call(c); get_process_ptr(c); }
    r[A10] = r[A0];
    set_result_flags(c,r[A10]);
    return sleep(c,meter.sleep,2,meter.eligibility_wake);
}
}

bool register_recovery_meter(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_sound_effects(s); bind_process_lists(s); bind_process_ptrs(s); bind_object_lists(s); bind_life_data(s);
    meter = {s("process_ptrs"),s("royal_rumble"),s("drone_meters_on"),s("NUM_OPPS"),s("RECVRBLK"),
             s("RECVR_L"),s("RECVR_R"),s("dufus_msg_on"),s("WRESTLE2::__blk224#begin_obj.after_beginobj"),
             s("PRCSLP"),s("SUCIDE"),s("WRESTLE2::__blk224.norum.wake"),s("WRESTLE2::__blk224.cont.wake"),
             s("WRESTLE2::__blk224.dont_bother.wake")};
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {s("getup_meter"),start_meter},{s("slide_offscr"),hide_meter},{meter.eligibility_wake,prepare_meter},
        {meter.hidden_wake,hidden_tick},{meter.visible_wake,wake_visible}
    };
    if (!error.empty()) return false;
    for (auto [addr,fn] : entries) if (!register_native_entry(addr, fn,"getup meter")) {
        error = "cannot register recovery meter";
        return false;
    }
    return true;
}
}

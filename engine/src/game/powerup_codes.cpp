// AWARD.ASM: each player's powerup codes share the deadline set by the first matching input.
#include "game/powerup_codes.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
enum Code { no_block, move_names, hyper_match, combos, ring_out, no_ring, buddy_mode, count };
enum Input { punch=1, block=2, superp=4, kick=8, up=32, down=64, left=128, right=256 };
struct Sequence {
    const char *entry;
    uint32_t flag;
    std::array<uint32_t,5> inputs;
    std::array<const char *,5> wakes;
};
constexpr Sequence codes[] = {
    {"no_block_powerup_check", G::BLOCKING_OFF, {block, block, block},
     {"AWARD::lp?416.wake", "AWARD::lp?418.wake", "AWARD::lp?420.wake"}},
    {"move_names_powerup_check", G::MOVE_NAMES_ON, {punch, punch, punch, punch},
     {"AWARD::lp?425.wake", "AWARD::lp?427.wake", "AWARD::lp?429.wake", "AWARD::lp?431.wake"}},
    {"hyper_match_powerup_check", G::HYPER_MATCH_ON, {left, punch, punch, block},
     {"AWARD::lp?439.wake", "AWARD::lp?441.wake", "AWARD::lp?443.wake", "AWARD::lp?445.wake"}},
    {"combos_powerup_check", G::COMBOS_ON, {right, punch, superp},
     {"AWARD::lp?450.wake", "AWARD::lp?452.wake", "AWARD::lp?454.wake"}},
    {"ring_out_powerup_check", G::RING_OUTS_ON, {down, punch, kick, block},
     {"AWARD::lp?459.wake", "AWARD::lp?461.wake", "AWARD::lp?463.wake", "AWARD::lp?465.wake"}},
    {"no_ring_powerup_check", G::NO_RING, {up, right, down, left},
     {"AWARD::lp?470.wake", "AWARD::lp?472.wake", "AWARD::lp?474.wake", "AWARD::lp?476.wake"}},
    {"buddy_mode_powerup_check", G::BUDDY_MODE, {block, block, block, block, block},
     {"AWARD::lp?482.wake", "AWARD::lp?484.wake", "AWARD::lp?486.wake", "AWARD::lp?488.wake", "AWARD::lp?490.wake"}}
};
uint32_t entries[count], wakes[count][5];
struct {
    uint32_t request, rumble, buddy_checked, show, status, opponents, drone_meters;
    uint32_t player, meters, sleep, die;
    std::array<uint32_t,7> switches;
} award;
native::Probe retry("powerup code: wait for matching input"), expired("powerup code: deadline expired"),
              advanced("powerup code: matched input"), requested("powerup code: flag requested");

uint32_t load_word(gsp_t *c, unsigned reg, uint32_t address)
{
    c->r[reg] = rd_word(c,address);
    set_result_flags(c,c->r[reg]);
    return c->r[reg];
}

void request(gsp_t *c, uint32_t flag)
{
    auto &r=c->r;
    r[A8]=gsp_add(c,gsp_sll(c,r[A8],5),award.request,0);
    r[A9]=rd_long(c,r[A8]);
    set_result_flags(c,r[A9]);
    r[A9]|=flag;
    c->z=!r[A9];
    wr_long(c,r[A8],r[A9]);
    native::hit(requested);
}

int start(gsp_t *c, Code id)
{
    if ((id==no_block || id==buddy_mode) && load_word(c,A14,award.rumble))
        return die(c,award.die);
    if (id==buddy_mode) {
        c->r[A14]=0;
        wr_word(c,award.buddy_checked,0);
    }
    c->r[A11]=0;
    c->z=1;
    return sleep(c,award.sleep,1,wakes[id][0]);
}

template<Code Id, unsigned Step>
int tick(gsp_t *c)
{
    auto &r=c->r;
    r[A11]=gsp_sub(c,r[A11],1,0);
    if (!r[A11]) { native::hit(expired); return start(c,Id); }
    r[A0]=r[A8]; set_result_flags(c,r[A0]);
    { const Frame frame(c); get_but_val_down(c); }
    r[A1]=r[A0]; r[A0]=r[A8]; set_result_flags(c,r[A0]);
    { const Frame frame(c); get_stick_val_down(c); }
    r[A0]=gsp_sll(c,r[A0],5)|r[A1]; c->z=!r[A0];
    if (!r[A0] || gsp_sub(c,r[A0],codes[Id].inputs[Step],0)) {
        native::hit(retry);
        return sleep(c,award.sleep,1,wakes[Id][Step]);
    }
    native::hit(advanced);
    if constexpr (Step==0) {
        r[A11]=2*eq::display::TSEC;
        set_result_flags(c,r[A11]);
    }
    if constexpr (Step+1<5 && codes[Id].inputs[Step+1])
        return sleep(c,award.sleep,1,wakes[Id][Step+1]);
    if constexpr (Id==buddy_mode) {
        if (load_word(c,A14,award.buddy_checked)) return die(c,award.die);
    }
    request(c,codes[Id].flag);
    return die(c,award.die);
}

int drone_meters(gsp_t *c)
{
    load_word(c,A11,award.status);
    if (gsp_sub(c,c->r[A11],3,0)) {
        load_word(c,A14,award.opponents);
        c->r[A14]=gsp_sub(c,c->r[A14],1,0);
        if (!c->r[A14]) {
            request(c,G::D_METERS_ON);
            wr_word(c,award.drone_meters,c->r[A9]);
        }
    }
    return die(c,award.die);
}

int player_checker(gsp_t *c)
{
    for (const auto child : {entries[no_block],entries[move_names],award.meters,entries[hyper_match],
                             entries[combos],entries[ring_out],entries[buddy_mode]})
        if (!create(c,G::PU_CHECK_PID,child)) return 1;
    return die(c,award.die);
}

int start_checkers(gsp_t *c)
{
    if (load_word(c,A14,award.show)) {
        c->r[A8]=0; c->z=1;
        wr_long(c,award.request,0); wr_long(c,award.request+32,0);
        for (const auto flag : award.switches) wr_word(c,flag,0);
        if (!create(c,G::PU_CHECK_PID,award.player)) return 1;
        c->r[A8]=1;
        if (!create(c,G::PU_CHECK_PID,award.player)) return 1;
    }
    return die(c,award.die);
}

template<Code Id>
bool bind_code(const Symbols &s)
{
    const auto &code=codes[Id];
    constexpr gsp_native_fn ticks[]={tick<Id,0>, tick<Id,1>, tick<Id,2>, tick<Id,3>, tick<Id,4>};
    entries[Id]=s(code.entry);
    if (!register_native_entry(entries[Id],[](gsp_t *c){return start(c,Id);},code.entry)) return false;
    for (unsigned i=0;i<code.wakes.size() && code.wakes[i];++i) {
        wakes[Id][i]=s(code.wakes[i]);
        if (!register_native_entry(wakes[Id][i],ticks[i],code.wakes[i])) return false;
    }
    return true;
}
}

bool register_powerup_codes(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_process_lists(s); bind_held_controls(s);
    award={s("p1powerup_request"),s("royal_rumble"),s("buddy_mode_checked"),s("do_show_options"),
           s("PSTATUS"),s("NUM_OPPS"),s("drone_meters_on"),s("player_powerup_checker"),
           s("drone_meters_powerup_check"),s("PRCSLP"),s("SUCIDE"),
           {s("blocking_off"),s("ring_out_on"),s("move_names_on"),s("drone_meters_on"),s("instant_combos_on"),
            s("hyper_speed_on"),s("no_ring_on")}};
    const auto parent=s("powerup_check");
    if (!error.empty()) return false;
    if (!bind_code<no_block>(s) || !bind_code<move_names>(s) || !bind_code<hyper_match>(s) ||
        !bind_code<combos>(s) || !bind_code<ring_out>(s) || !bind_code<no_ring>(s) || !bind_code<buddy_mode>(s) ||
        !register_native_entry(award.meters,drone_meters,"drone_meters_powerup_check") ||
        !register_native_entry(award.player,player_checker,"player_powerup_checker") ||
        !register_native_entry(parent,start_checkers,"powerup_check")) {
        if (error.empty()) error="cannot register AWARD powerup codes";
        return false;
    }
    return error.empty();
}
}

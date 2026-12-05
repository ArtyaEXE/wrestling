#include "../machine_compare.h"
#include "../sound_writes.h"
#include "xlat/eq.h"
#include <cstdio>
#include <array>
#include <optional>
#include <vector>
namespace wwf::game { bool register_anim(const SymbolLookup &,std::string &); }
namespace {
using Diagnostic=std::array<uint32_t,5>;
std::vector<Diagnostic> *log_entries;
int diagnostic(gsp_t *c) {
    using namespace wwf::game;
    log_entries->push_back({c->r[A1],c->r[A2],c->r[SP],rd_long(c,c->r[SP]+128),
                            rd_word(c,c->r[A13]+wwf::eq::plyr::COMBO_COUNT)});
    return 0;
}
uint32_t handler;
unsigned visits;
int finish(gsp_t *c) { c->budget = 0; return 1; }
void observe(gsp_t *c, void *) { if (c->pc == handler) ++visits; }
int redirect_script(gsp_t *c)
{
    using namespace wwf::game;
    wr_long(c, c->r[A10] + 48, c->r[A8]);
    return returns(c);
}

constexpr struct { int16_t count, threshold; } comparisons[] = {
    {-32768, 32767}, {32767, -32768}, {-32768, -32768}, {32767, 32767},
    {-10, -10}, {-9, -10}, {-11, -10}, {-1, 0}, {0, -1}, {0, 0}, {1, 1}, {21, 22},
};
constexpr unsigned conditional_branches[] = {29, 30, 45, 46, 67, 70, 72, 74, 75, 83, 88, 89, 90, 91, 92, 119, 120};
constexpr unsigned continuations[] = {0, 1, 17, 25, 32, 43, 47, 60, 61, 62, 118};
constexpr unsigned held_orientation[] = {82, 85, 106, 109, 112, 129};
}

int check_state()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace N = eq::anim;
    namespace L = eq::lifebar_asm;
    namespace G = eq::game;
    namespace M = eq::mproc;
    namespace R = eq::ring;
    namespace RP = eq::ropes_asm;
    machine::Machine orig, port;
    std::string error;
    if (!orig.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    game_ram_bytes = orig.ram.data();
    const SymbolLookup lookup = [&](const char *name) { return orig.symbol(name); };
    if (!initialize_ring_lines(&orig.cpu, {lookup, error})) return 2;
    const auto initial = orig.ram;
    unsigned cases = 0, waits = 0, branches = 0, bytes = 0, children = 0, video_landings = 0, missing_victims = 0;
    unsigned pin_timer_writes = 0, skipped_announcers = 0, direct_lockups = 0;
    unsigned mismatches = 0;
    unsigned branch_outcomes[131][2]{};
    unsigned wait_outcomes[131][2]{};
    constexpr uint32_t register_seed = 0x765a1230;
    for (unsigned id : {26,55,105,66,0,9,42,47,54,72,124,125,19,25,43,53,60,61,62,67,85,86,92,103,118,119,120,126,129,130,36,59,63,65,78,87,111,112,121,115,
                        5,12,15,16,21,49,51,58,97,104,107,127,128,29,45,70,83,88,89,90,91,1,17,32,
                        33,34,50,82,106,109,10,18,68,80,81,113,11,20,28,73,84,
                        4,6,7,14,98,99,114,117,35,37,41,74,75,77,31,57,100,122,46,64,69,79,102,
                        52,53,56,76,108,116,30,123})
    for (unsigned mask = 0; mask < 96; ++mask) {
        const bool continuation = std::find(std::begin(continuations), std::end(continuations), id)
                                  != std::end(continuations);
        const bool uses_held = std::find(std::begin(held_orientation), std::end(held_orientation), id)
                               != std::end(held_orientation);
        const bool uses_link = uses_held || id == 10 || id == 11 || id == 63 || id == 64 || id == 79 ||
                               id == 80 || id == 81 || id == 105 || id == 111 || id == 113;
        uint32_t scratch = 0;
        if (id == 70 || id == 105 || id == 106 || id == 109 || id == 112 || id == 129) scratch = 1u << A11;
        if (id == 10) scratch = 1u << A2;
        if (id == 82) scratch = (1u << A2) | (1u << A3);
        sound_bench::Output output[2];
        std::vector<Diagnostic> diagnostics[2];
        for (auto *m : {&orig,&port}) {
            m->ram = initial; game_ram_bytes = m->ram.data(); gsp_native_clear();
            auto &c = m->cpu;
            auto sym = [&](const char *name) { return m->symbol(name); };
            gsp_set_st(&c,mask&1 ? 0xf0000030 : 0x30);
            for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = register_seed + reg;
            c.r[SP] = eq::sys::STCKST; m->hcount_seed = 123 + mask;
            const auto fighter = sym("SPRCSTR"), opponent = fighter + eq::mproc::SPRCSIZ;
            c.r[A13] = fighter; c.r[A10] = fighter + (mask&2 ? P::ANIMODE : P::ANIMODE2);
            const auto script = sym("OBJSTR"), table = script + 1280, alternate = script + 1792;
            const auto image = script + 2176, command_pc = c.r[A10] + 48, count = c.r[A10] + 80;
            const auto base = c.r[A10] + 16;
            const auto inactive_base = fighter + (mask & 2 ? P::ANIBASE2 : P::ANIBASE);
            const auto initial_base = id == 1 ? alternate : script + 256;
            const auto expected_base = id == 32 || id == 118 ? alternate : initial_base;
            if (continuation) {
                wr_long(&c, base, initial_base);
                wr_long(&c, inactive_base, script + 512);
            }
            wr_word(&c,fighter+P::ANIMODE,mask&4 ? N::MODE_STATUS : N::MODE_NORMAL);
            wr_long(&c,command_pc,script); wr_word(&c,count,0x6a73);
            wr_word(&c,fighter+P::WRESTLERNUM,mask%9); wr_word(&c,fighter+P::ANI_SPEED,256);
            wr_word(&c,fighter+P::CLOSEST_NUM,2); wr_long(&c,sym("process_ptrs")+64,opponent);
            wr_word(&c,opponent+P::WRESTLERNUM,mask%9);
            wr_word(&c,fighter+P::INRING,mask&1); wr_word(&c,opponent+P::INRING,(mask>>1)&1);
            wr_long(&c,fighter+P::ATTACH_PROC,mask%3 ? opponent : 0);
            wr_long(&c,opponent+P::ATTACH_PROC,mask%4 == 2 ? fighter : mask%4 == 3 ? opponent : 0);
            wr_word(&c,opponent+P::OBJ_CONTROL,mask&4 ? eq::display::M_FLIPH : 0);
            wr_word(&c,opponent+P::NEW_FACING_DIR,(mask%4)+5);
            wr_word(&c,fighter+P::HITBLOCKER,mask&1); wr_word(&c,fighter+P::GETUP_TIME,mask&1);
            wr_long(&c,fighter+P::STATUS_FLAGS,0x10014002);
            wr_long(&c,sym("RAND"),0x45eace71u*mask);
            wr_long(&c,table+32*(mask%9),alternate); wr_long(&c,image,0x12345678);
            output[m == &port].attach(*m);
            sound_bench::prepare(*m);
            if (mask&16) wr_word(&c,sym("SOUNDSUP"),1);
            c.r[A12] = fighter + eq::mproc::SPRCSIZ - 192;
            if (!(scratch & (1u << A11))) c.r[A11] = opponent;
            wr_word(&c,opponent + P::PLYRMODE,mask%5);
            wr_word(&c,fighter + P::FACING_DIR,mask%2 ? 8 : 4);
            wr_word(&c,fighter + P::NEW_FACING_DIR,mask&2 ? 8 : 4);
            wr_word(&c,fighter + P::PLYR_HIT_SIDE,mask&4 ? 8 : 4);
            wr_word(&c,fighter + P::OBJ_CONTROL,mask&8 ? eq::display::M_FLIPH : 0);
            wr_long(&c,fighter + P::OBJ_YVEL,mask%3 == 0 ? 65536 : mask%3 == 1 ? 0 : -65536);
            wr_word(&c,fighter + P::GROUND_Y,9); wr_word(&c,fighter + P::OBJ_YPOSINT,5+mask%12);
            wr_word(&c,opponent + P::GROUND_Y,16); wr_word(&c,opponent + P::OBJ_YPOSINT,13+mask%8);
            if (id == 26) {
                const int elapsed[] = {-13,-12,-11,0,10,11,12,13};
                wr_word(&c,sym("PCNT"),129);
                wr_word(&c,fighter+P::FOOT_PCNT,129-elapsed[mask%8]);
                if (mask >= 64) wr_word(&c, c.r[A10] + P::WRESTLERNUM, mask % 8);
            }
            if (id == 55)
                wr_word(&c,sym("reduce_bog"),mask&8);
            if (id == 56 || id == 66) {
                wr_word(&c,fighter+P::PLYRNUM,0);
                wr_word(&c,opponent+P::PLYRNUM,1);
                wr_word(&c,opponent+P::PLYR_SIDE,1);
                wr_word(&c,fighter+P::PLYRMODE,P::MODE_NORMAL);
                wr_word(&c,opponent+P::PLYRMODE,P::MODE_NORMAL);
                wr_long(&c,sym("process_ptrs"),fighter);
                wr_long(&c,sym("process_ptrs")+32,opponent);
                wr_long(&c,sym("process_ptrs")+64,0);
                wr_long(&c,fighter+P::WHOIHIT,opponent);
                wr_long(&c,opponent+P::WHOHITME,fighter);
                wr_long(&c,sym("speed_adjustment"),65536);
                wr_word(&c,sym("any_hits"),1);
                wr_word(&c,sym("life_data")+L::PLT_LIFE,96);
                wr_word(&c,sym("life_data")+eq::lifebar_asm::PLT_SIZE+eq::lifebar_asm::PLT_LIFE,96);
                wr_long(&c,sym("PCNT"),301);
                const unsigned elapsed[] = {0,20,21,29,30,31};
                wr_word(&c,opponent+P::LAST_DAMAGE,mask&32 ? 0 : 301-elapsed[mask%6]);
                wr_word(&c,fighter+P::NEXT_DAMAGE,mask&8 ? 13 : 0);
                wr_long(&c,fighter+P::SPECIAL_DAMAGE_TIME,300+mask%3);
            }
            const auto damage_profile = mask / 16;
            const auto health_child = sym("PRCSTR");
            if (id == 66 && damage_profile >= 3) {
                wr_long(&c, sym("ACTIVE"), fighter);
                wr_long(&c, fighter, 0);
                wr_long(&c, sym("FREE"), health_child);
                wr_long(&c, health_child, 0);
                wr_word(&c, sym("any_hits"), 0);
                wr_word(&c, fighter + P::RISK, damage_profile == 4 ? (mask & 4 ? 0x8000u : 1u) : 0);
                if (damage_profile == 5) wr_word(&c, opponent + P::PLYRMODE, P::MODE_BLOCK);
            }
            if (id == 42) {
                const auto announcer = opponent + eq::mproc::SPRCSIZ;
                wr_word(&c,fighter+P::STATUS_FLAGS,mask&1 ? 1u<<P::B_PINNED : 0);
                wr_long(&c,sym("ACTIVE"),mask&2 ? announcer : 0);
                wr_long(&c,announcer,0);
                wr_word(&c,announcer+eq::mproc::PROCID,eq::game::ANNC_PID);
                wr_long(&c,announcer+eq::mproc::PWAKE,sym("arw_bwait"));
                wr_word(&c,announcer+eq::mproc::PTIME,37);
                wr_word(&c,sym("p1rounds"),mask&8 ? 2 : 0);
                wr_word(&c,sym("p2rounds"),mask&16 ? 2 : 0);
                std::fill(m->fb.begin(),m->fb.end(),0);
                wr_word(&c,eq::mproc::PTIME,37);
                wr_long(&c,eq::mproc::PWAKE,mask&4 ? sym("arw_bwait") : 0);
            }
            wr_long(&c,fighter+P::ATTIMG_CUR_FRAME,image+512);
            wr_word(&c,fighter+P::STARS_FLAG,31);
            if (id==115) {
                std::fill(m->fb.begin(),m->fb.end(),0x5aa5);
                wr_word(&c,fighter+P::COMBO_COUNT,mask&1);
                wr_long(&c,fighter+P::WHOIHIT,mask&4 ? opponent : 0);
                wr_word(&c,sym("PCNT"),0x4627+mask);
                log_entries=&diagnostics[m==&port];
                if (!(mask & 32) && !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"missing combo victim")) return 2;
            }
            if (id==111)
                std::fill(m->fb.begin(),m->fb.end(),0x5aa5);
            const auto recovery_ticks = mask & 8 ? 0x8000u : mask & 4 ? 0xfff8u : 120u;
            const auto recovery_target = mask & 16 ? 0u : mask & 4 ? opponent : opponent + M::SPRCSIZ;
            const auto heal_amount = mask & 4 ? 9u : mask & 8 ? 0xfff7u : 0u;
            if (id == 52 || id == 53) {
                wr_word(&c, fighter + P::PLYR_DIZZY, mask & 4);
                wr_word(&c, fighter + P::GETUP_TIME, id == 52 ? 77 : mask & 4 ? 9 : mask & 8 ? 0xffffu : 0);
            }
            if (id == 76) {
                const auto third = opponent + M::SPRCSIZ;
                wr_long(&c, fighter + P::ATTACH_PROC, mask & 4 && recovery_target ? opponent : 0);
                wr_long(&c, fighter + P::WHOIHIT, recovery_target ? third : 0);
                for (auto who : {opponent, third}) {
                    wr_word(&c, who + P::GETUP_TIME, 77);
                    wr_word(&c, who + P::DELAY_METER, 400);
                    wr_word(&c, who + P::PLYR_DIZZY, mask & 32);
                }
            }
            if (id == 108) {
                std::fill(m->fb.begin(), m->fb.end(), 0x5aa5);
                const auto victim = mask & 32 ? 0u : opponent;
                wr_word(&c, fighter + P::PLYR_DIZZY, mask & 4);
                wr_long(&c, fighter + P::WHOIHIT, victim);
                wr_word(&c, victim + P::PLYRMODE, mask & 16 ? P::MODE_BLOCK : P::MODE_NORMAL);
                wr_word(&c, victim + P::IMMOBILIZE_TIME, 77);
                for (auto offset : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL})
                    wr_long(&c, victim + offset, 0x12345678u);
            }
            if (id == 116) {
                const auto victim = mask & 32 ? 0u : opponent;
                wr_word(&c, victim + P::PLYRMODE, mask & 16 ? P::MODE_DEAD : P::MODE_NORMAL);
                wr_long(&c, fighter + P::WHOIHIT, victim);
                wr_word(&c, fighter + P::PLYRNUM, 0);
                wr_word(&c, fighter + P::PLYR_SIDE, 0);
                wr_word(&c, fighter + P::COMBO_START, mask & 1);
                wr_word(&c, sym("life_data") + L::PLT_COMBO_SIZE, mask & 8 ? 15 : 5);
                wr_long(&c, sym("meter_data") + L::MD_COMBO, image + 512);
                const auto second = health_child + M::PRCSIZ;
                wr_long(&c, sym("ACTIVE"), fighter);
                wr_long(&c, fighter, 0);
                wr_long(&c, sym("FREE"), health_child);
                wr_long(&c, health_child, second);
                wr_long(&c, second, 0);
            }
            wr_word(&c,sym("PSTATUS"),mask%4);
            wr_long(&c,sym("switches_down"),mask&4 ? 0xfedc3217u : 0);
            wr_long(&c,sym("switches_down")+32,mask&8 ? 0x5132712fu : 0);
            if (id==87) wr_long(&c,sym("FREE"),opponent+eq::mproc::SPRCSIZ);
            if ((id == 15 || id == 16) && (mask & 8))
                wr_word(&c, fighter + P::ANIMODE, rd_word(&c, fighter + P::ANIMODE) | N::MODE_NOGRAVITY);
            if (id == 21 || id == 125) {
                wr_long(&c, fighter + P::OBJ_XPOS, 0xfffd8075u);
                wr_long(&c, fighter + P::OBJ_YPOS, 0x00229876u);
                wr_long(&c, fighter + P::OBJ_ZPOS, 0x7fffdc12u);
                wr_word(&c, fighter + P::GROUND_Y, mask & 8 ? 0xfffau : 24u);
                wr_word(&c, fighter + P::SCROLL_Y, 7);
            }
            if (id == 97) {
                wr_long(&c, fighter + P::PUNCHB_COUNT, 0x56781234);
                wr_long(&c, fighter + P::SPUNCHB_COUNT, 0xffff5aa5);
                wr_long(&c, fighter + P::SKICKB_COUNT, 0xa55a0101);
            }
            if (id == 104 || id == 128) wr_word(&c, fighter + P::SAFE_TIME, 0x12);
            if (id == 128) wr_word(&c, fighter + P::CLIMBING_THRU, 0x23);
            if (id == 127) wr_word(&c, fighter + P::SCROLL_Y, 0x34);
            const uint32_t field_offset = mask & 8 ? 0u - 16 : P::PLYR_DIZZY_CNT;
            const uint32_t word_value = mask & 4 ? 0xffeeu : 19u;
            if (id == 49 || id == 51 || id == 107)
                wr_long(&c, fighter + field_offset, 0x12340000u | (mask & 1 ? word_value : 0));
            if (uses_link) {
                const auto link = (mask / 4) % 4;
                const auto third = opponent + eq::mproc::SPRCSIZ;
                wr_long(&c, fighter + P::ATTACH_PROC, link == 0 ? 0u : opponent);
                wr_long(&c, opponent + P::ATTACH_PROC, link == 2 ? fighter : link == 3 ? third : 0u);
                if ((id == 64 || id == 79) && link == 0)
                    wr_long(&c, P::ATTACH_PROC, 0);  // The backlink read for a null address lands in video RAM.
            }
            if (id == 11 || id == 111) {
                wr_word(&c, fighter + P::ANIMODE, mask & 64 ? 0 : 1u << N::MODE_KEEPATTACHED_BIT);
                wr_word(&c, opponent + P::ANIMODE, mask & 16 ? 1u << N::MODE_GHOST_BIT : 0);
            }
            if (uses_held) {
                wr_word(&c, fighter + P::FACING_DIR, mask & 1 ? eq::game::MOVE_RIGHT : eq::game::MOVE_LEFT);
                wr_word(&c, fighter + P::PLYR_HIT_SIDE, mask & 32 ? eq::game::MOVE_RIGHT : eq::game::MOVE_LEFT);
                wr_word(&c, fighter + P::NEW_FACING_DIR, mask & 16 ? eq::game::MOVE_RIGHT : eq::game::MOVE_LEFT);
                wr_word(&c, opponent + P::FACING_DIR, mask & 1 ? eq::game::MOVE_LEFT : eq::game::MOVE_RIGHT);
                wr_word(&c, opponent + P::NEW_FACING_DIR, eq::game::MOVE_DOWN_RIGHT);
                wr_word(&c, opponent + P::OBJ_CONTROL, mask & 1 ? eq::display::M_FLIPH : 0);
                wr_long(&c, opponent + P::OBJ_XPOS, 0x7fff13a5u);
                wr_long(&c, opponent + P::OBJ_YPOS, 0xfffe2cb9u);
                wr_long(&c, opponent + P::OBJ_XVEL, 0x6a3587u);
            }
            if (id == 10) {
                constexpr unsigned modes[] = {P::MODE_PUPPET, P::MODE_ATTACHED, P::MODE_PUPPET2,
                                              P::MODE_NORMAL, P::MODE_DEAD, P::MODE_RUNNING};
                wr_word(&c, opponent + P::PLYRMODE, modes[mask / 16]);
            }
            if (id == 105)
                wr_word(&c, opponent + P::PLYRMODE, mask & 16 ? P::MODE_DEAD : P::MODE_NORMAL);
            if (id == 80 || id == 81)
                wr_word(&c, opponent + P::ANIMODE, mask & 16 ? N::MODE_STATUS | N::MODE_FRICTION : N::MODE_STATUS);
            if (id == 68 && (mask & 16))
                wr_word(&c, fighter + P::ANIMODE, rd_word(&c, fighter + P::ANIMODE) | N::MODE_WAITHITOPP);
            if (id == 9 || id == 18) {
                wr_long(&c, fighter + P::ATTACH_XOFF, 0x6ab21345);
                wr_word(&c, fighter + P::ATTACH_ZOFF, 0x4781);
            }
            if (id == 113) {
                const auto victim = mask & 16 ? 0u : mask & 32 ? opponent + eq::mproc::SPRCSIZ : opponent;
                wr_long(&c, fighter + P::WHOIHIT, victim);
                std::fill(m->fb.begin(), m->fb.end(), 0x5aa5);
            }
            if (id == 20) {
                wr_word(&c, fighter + P::BUT_VAL_CUR, mask & 16 ? 4 : 0);
                wr_word(&c, fighter + P::NEW_FACING_DIR, mask & 4 ? eq::game::MOVE_RIGHT : eq::game::MOVE_LEFT);
            }
            if (id == 84) {
                const unsigned situation = mask / 16;
                wr_long(&c, fighter + P::STATUS_FLAGS, situation == 3 && (mask & 4) ? P::M_ZOMBIE : 0);
                wr_word(&c, fighter + P::PLYRMODE, situation == 4 ? P::MODE_DEAD : P::MODE_NORMAL);
                wr_word(&c, fighter + P::PLYR_TYPE, P::PTYPE_PLAYER);
                wr_word(&c, fighter + P::IMMOBILIZE_TIME, situation == 0 ? 6 : 0);
                wr_word(&c, fighter + P::GETUP_TIME, situation == 1 ? 8 : 0);
                wr_word(&c, fighter + P::I_WILL_DIE, situation == 5 ? 1 : 0);
                wr_word(&c, fighter + P::STICK_VAL_CUR, situation == 3 ? eq::game::MOVE_DOWN : 0);
                wr_word(&c, fighter + P::OBJ_ZPOSINT, 220);
                wr_word(&c, fighter + P::Z_BOUND, situation == 3 && (mask & 8) ? 222 : 0);
                wr_word(&c, fighter + P::PLYRNUM, 0);
                wr_word(&c, fighter + P::PLYR_SIDE, 0);
                wr_word(&c, sym("life_data") + L::PLT_LIFE, 133);
                wr_word(&c, sym("life_data") + L::PLT_CLIFE, L::LIFE_MAX);
                wr_long(&c, sym("meter_data") + L::MD_LIFE, image + 768);
            }
            const auto tick = mask & 4 ? 0xffeeu : 1257u;
            if (id == 7 || id == 117)
                wr_word(&c, sym("round_tickcount"), tick);
            if (id == 4) {
                constexpr uint16_t delays[] = {0x8000, 0, 359, 360, 361, 675};
                wr_word(&c, fighter + P::PLYRMODE, mask & 4 ? P::MODE_DEAD : P::MODE_NORMAL);
                wr_word(&c, fighter + P::CLIMBING_THRU, 1);
                wr_word(&c, fighter + P::DELAY_METER, delays[mask / 16]);
            }
            if (id == 6 || id == 7 || id == 14) {
                wr_word(&c, fighter + P::ANIMODE, rd_word(&c, fighter + P::ANIMODE) | N::MODE_FRICTION |
                                                (id == 7 ? N::MODE_CHECKHIT | N::MODE_WAITHITOPP : 0));
                wr_word(&c, fighter + P::ATTACH_ZOFF, 13);
                wr_long(&c, fighter + P::STATUS_FLAGS, 0x9350a400u | (mask & 8 ? P::M_SMART_ATTACK : 0));
                wr_long(&c, fighter + P::SMART_TARGET, opponent);
                wr_long(&c, fighter + P::OBJ_ATTXOFF, 0x1234abcd);
                wr_long(&c, fighter + P::OBJ_ATTZOFF, 0xabcd1234);
                wr_long(&c, fighter + P::OBJ_ATTHEIGHT, 0x6c5a1234);
            }
            if (id == 99) {
                constexpr uint16_t counters[] = {0, 1, 9, 0x7fff, 0x8000, 0xffff};
                wr_word(&c, fighter + P::RPT_COUNT, counters[mask / 16]);
            }
            constexpr uint16_t repeat_limits[] = {0, 1, 7, 0xffff, 0xffee, 0x8000};
            const auto repeat = repeat_limits[mask / 16];
            const auto initial_random = rd_long(&c, sym("RAND"));
            const auto queue_first = sym("ANNOUNCE_QUEUE"), queue_end = sym("EOF_ANNOUNCE_QUEUE");
            const auto queue_next = mask & 64 ? queue_end - 16 : queue_first + 32;
            const auto combo = mask & 4 ? 7 : mask & 8 ? 8 : 6;
            if (id == 114) {
                wr_word(&c, fighter + P::COMBO_COUNT, combo);
                wr_long(&c, fighter + P::WHOIHIT, mask & 1 ? opponent : 0);
                wr_word(&c, opponent + P::IMMOBILIZE_TIME, 17);
                wr_long(&c, sym("NEXT_ANN_QUEUE"), queue_next);
                wr_long(&c, sym("CURRENT_ANN_QUEUE"), mask & 16 ? queue_first : queue_next);
                for (const char *speaker : {"vincedur", "randydur", "howarddur"})
                    wr_word(&c, sym(speaker), mask & 32 ? 35 : 0);
            }
            const auto ring_center = R::RING_X_CENTER << 16;
            constexpr int32_t rope_offsets[] = {-0x18000, 0x8000, 0, 0x18000};
            const auto rope_x = ring_center + rope_offsets[(mask >> 2) & 3];
            const auto rope_index = (mask & 8) ? 1u : 0u;
            const auto rope_depth = (mask & 16) ? G::RZ_NORM : G::RZ_HIGH;
            std::array<uint32_t, 4> rope_processes{};
            const bool has_ropes = id == 35 || id == 36 || id == 37 || id == 41 || id == 55 || id == 77;
            if (has_ropes) {
                for (unsigned side = 0; side < rope_processes.size(); ++side) {
                    rope_processes[side] = mask & 64 && id != 41 ? 0 : opponent + (side + 1) * eq::mproc::SPRCSIZ;
                    wr_long(&c, sym("front_rproc") + side * 32, rope_processes[side]);
                }
                wr_long(&c, fighter + P::OBJ_XPOS, rope_x);
                wr_long(&c, fighter + P::OBJ_ZPOS, (R::RING_TOP + (mask & 8 ? 136 : 15)) << 16);
                if (id == 41) {
                    for (unsigned side : {G::ROPE_LEFT, G::ROPE_RIGHT}) {
                        const auto track = rope_processes[side] + RP::PDBLKSTART + rope_index * RP::PDBLKSIZ;
                        const auto piece = image + (side + 1) * 512;
                        wr_long(&c, track, piece);
                        wr_long(&c, track + RP::PD_OBJ2, piece + 256);
                        wr_word(&c, piece + eq::display::OZPOS, 0x346 + side);
                        wr_word(&c, piece + 256 + eq::display::OZPOS, 0x779);
                    }
                }
            }
            const auto effect_process = sym("PRCSTR"), new_process = effect_process + M::PRCSIZ;
            const auto name = mask & 4 ? 0xffedu : 12u;
            const auto shake_ticks = mask & 4 ? 9u : mask & 8 ? 0xffffu : 0u;
            const auto trail_case = mask / 16;
            const bool existing_trail = trail_case == 1 || trail_case == 3 || trail_case == 5;
            if (id == 31 || id == 57 || id == 100 || id == 122) {
                wr_long(&c, sym("ACTIVE"), fighter);
                wr_long(&c, fighter, 0);
                wr_long(&c, sym("FREE"), new_process);
                wr_long(&c, new_process, 0);
            }
            if (id == 57)
                wr_word(&c, fighter + P::STARS_FLAG, mask & 4 ? 31 : 0);
            if (id == 100) {
                const auto trail = fighter + P::SHADTRAIL_PROC;
                wr_long(&c, fighter, existing_trail ? effect_process : 0);
                wr_long(&c, effect_process, 0);
                wr_long(&c, trail, existing_trail ? effect_process : 0);
                wr_word(&c, sym("reduce_bog"), trail_case >= 4);
                wr_word(&c, fighter + P::PLYRNUM, mask % 4);
                wr_long(&c, effect_process + M::PWAKE, sym("PRCSLP"));
            }
            constexpr int16_t attack_durations[] = {0, -1, -32768, 1, 94, 32767};
            const auto duration = attack_durations[mask / 16];
            unsigned pos = script;
            auto word = [&](uint32_t value) { wr_word(&c,pos,value); pos += 16; };
            auto wide = [&](uint32_t value) { wr_long(&c,pos,value); pos += 32; };
            const bool literal_zero = id == 0 && (mask & 1);
            word(literal_zero ? 0u : 0x8000u | id);
            const auto pose_ticks = mask & 32 ? 19u : 7u;
            const bool mutual_link = ((mask / 4) % 4) == 2;
            const auto secondary_script = table + 640;
            constexpr uint32_t slide_speed = 0x0003f027u;
            struct {
                uint32_t target = 0;
                unsigned calls = 0;
            } code;
            std::optional<bool> expected_branch;
            switch (id) {
            case 4: word(mask & 8 ? P::MODE_HEADHOLD : P::MODE_RUNNING); break;
            case 5: wide(mask & 4 ? 0x80002468u : 0x00031a82u); break;
            case 6: word(word_value); wide(0xffef0031u + mask); wide(0x00100029u + mask); break;
            case 14:
                word(word_value);
                wide(0xffec0023u + mask);
                wide(0x002fffd0u + mask);
                wide(0x003c0019u + mask);
                break;
            case 17: case 32: wide(alternate); break;
            case 46: {
                const auto trial = mask / 16;
                const bool from_right = mask & 4;
                const bool apron = trial == 3 || trial == 4;
                const bool fence = trial == 5;
                const auto line = sym(apron ? (from_right ? "vln_right_matedge" : "vln_left_matedge")
                                            : fence ? (from_right ? "vln_left_fence" : "vln_right_fence")
                                                    : (from_right ? "vln_left_rope" : "vln_right_rope"));
                const auto z = rd_word(&c, line + 16) + 10;
                const auto line_x = rd_word(&c, line + 64 + 16 * 10);
                const auto delta = (trial == 2 || trial == 4) ? 31u : 5u;
                const auto target_x = apron && !from_right ? line_x - delta : line_x + delta;
                const auto range = trial == 4 && !from_right ? 16000u : 12u;
                wr_word(&c, fighter + P::ANIMODE, trial == 0 ? 0 : N::MODE_STATUS);
                wr_word(&c, fighter + P::INRING, apron || fence);
                wr_word(&c, fighter + P::OBJ_ZPOSINT, fence ? 0 : z);
                wr_word(&c, opponent + P::OBJ_ZPOSINT, z);
                wr_word(&c, opponent + P::OBJ_XPOSINT, target_x);
                wr_word(&c, fighter + P::OBJ_XPOSINT, from_right ? target_x + 90 : target_x - 90);
                wr_long(&c, fighter + P::WHOIHIT, opponent);
                wr_long(&c, fighter + P::OBJ_XVEL, 0x6543);
                word(range); wide(slide_speed); wide(alternate);
                expected_branch = trial == 0 || trial == 2 || trial == 4;
                break;
            }
            case 21:
                word(word_value);
                word(mask & 8 ? 0xfff8u : 11u);
                word(mask & 16 ? 0x7fffu : 0x8000u);
                break;
            case 49: word(field_offset); break;
            case 51: word(mask & 16 ? command_pc - fighter : field_offset); word(word_value); break;
            case 104: case 127: word(word_value); break;
            case 107:
                word(mask & 16 ? command_pc - fighter : field_offset);
                wide(mask & 16 ? alternate : 0x6789abcdu);
                break;
            case 26:
                word(mask < 32 ? eq::sound_h::run_snd : mask < 64 ? 0x3cu : 0x8000u | (mask % 16));
                break;
            case 31: word(shake_ticks); break;
            case 52: case 76: case 108: word(recovery_ticks); break;
            case 56: word(heal_amount); break;
            case 55: word(4+(mask>>1)); break;
            case 105: word(P::MODE_RUNNING); break;
            case 80: case 81: word(N::MODE_FRICTION | N::MODE_NOGRAVITY); break;
            case 66: word(9); word(3); break;
            case 9: wide(0xfe921357u + mask); break;
            case 18: wide(0x79ca1234u + mask); word(mask & 16 ? 0xfffau : 8u); break;
            case 20: word(mask & 32 ? 34 : 2); break;
            case 28: word(mask * 11); break;
            case 30:
                if (mask < 32) {
                    code.target = sym("SUCIDE");
                    c.r[A8] = mask & 4 ? alternate : script + 48;
                    if (!gsp_native_register(code.target, 1, redirect_script, "changes the saved animation continuation"))
                        return 2;
                    expected_branch = (mask & 4) != 0;
                } else if (mask < 64) {
                    code.target = sym("close_door");
                    wr_word(&c, sym("close_the_door"), 5);
                } else {
                    code.target = sym("__blk503#dead_or_dying");
                    wr_word(&c, fighter + P::PLYRNUM, 0);
                    wr_word(&c, fighter + P::I_WILL_DIE, mask & 4);
                    wr_word(&c, sym("life_data") + L::PLT_LIFE, mask & 8 ? 0 : 72);
                }
                if (!code.target) return 2;
                wide(code.target);
                break;
            case 35: case 37: word(mask & 16 ? 0xffffu : 3u); break;
            case 41: word(rope_index); word(rope_depth); break;
            case 57: word((mask >> 2) & 3); break;
            case 74: case 75: {
                const auto direction = mask % 3;
                const bool use_opponent = mask & 4;
                const bool right = mask & 8;
                const bool outside = mask & 32;
                const auto distance = mask & 16 ? 11u : 10u;
                const auto target = use_opponent ? opponent : fighter;
                const auto line = sym(right ? "vln_right_rope" : "vln_left_rope");
                const auto top = rd_word(&c, line + 0x10);
                const auto row = mask % 13;
                const auto x = rd_word(&c, line + 0x40 + 16 * row);
                wr_word(&c, fighter + P::OBJ_ZPOSINT, top + row);
                wr_word(&c, opponent + P::OBJ_ZPOSINT, 0);
                wr_word(&c, fighter + P::INRING, outside);
                wr_word(&c, fighter + P::OBJ_XPOSINT, right ? R::RING_TOP_LEFT : R::RING_TOP_RIGHT);
                const bool face_right = direction == 1 ? !right : right;
                wr_word(&c, target + P::FACING_DIR, face_right ? G::MOVE_RIGHT : G::MOVE_LEFT);
                wr_word(&c, target + P::OBJ_XPOSINT, x + distance);
                word(direction | (use_opponent ? 0x100u : 0u));
                word(10);
                wide(alternate);
                expected_branch = !outside && ((distance == 10) == (id == 74));
                break;
            }
            case 98: word(repeat); break;
            case 100:
                if (trail_case < 2) word(0);
                else { wide(0x9186734d); word(2 + mask % 5); word(20 + mask % 5); }
                break;
            case 117: word(word_value); word(static_cast<uint16_t>(duration)); break;
            case 116: word(1); word(mask); word(mask ^ 15u); break;
            case 122: word(name); break;
            case 29: case 45:
                wide(alternate);
                expected_branch = ((mask & 4) != 0) == (id == 29);
                break;
            case 70: {
                const auto current = mask % 5;
                const auto requested = mask & 8 ? current : (current + 1) % 5;
                word(mask & 4 ? ~requested : requested);
                wide(alternate);
                expected_branch = (current == requested) != ((mask & 4) != 0);
                break;
            }
            case 72: case 83:
                wide(alternate);
                expected_branch = ((mask & 1) != 0) == (id == 83);
                break;
            case 88: case 89: {
                auto [presses, threshold] = comparisons[(mask / 4) % std::size(comparisons)];
                auto offset = field_offset;
                if (mask & 32) {
                    // The saved continuation is also the value being compared.
                    offset = command_pc - fighter;
                    presses = static_cast<int16_t>(pos + 64);
                    threshold = static_cast<int16_t>(presses + int(mask % 3) - 1);
                } else {
                    wr_word(&c, fighter + offset, static_cast<uint16_t>(presses));
                }
                word(offset);
                word(static_cast<uint16_t>(threshold));
                wide(alternate);
                expected_branch = (presses < threshold) == (id == 89);
                break;
            }
            case 90: case 91:
                wr_word(&c, fighter + P::RPT_COUNT, mask & 4 ? 0 : mask & 8 ? 0xffffu : 3u);
                wide(alternate);
                expected_branch = ((mask & 4) == 0) == (id == 90);
                break;
            case 69: wide(mask & 16 ? 0 : image); word(mask-32); break;
            case 124: wide(mask & 16 ? 0 : image); wide(0xff528134u + mask); word(mask-32); break;
            case 36: word(mask%8); break;
            case 59: word(mask%5); break;
            case 63: case 79: {
                const auto row = table + 640, held_image = image + 1536;
                const auto holder_image = image + 512, holder_primary = image + 1024;
                const auto speed = mask & 16 ? 320u : 192u;
                wr_long(&c, table + 32 * (mask % 9), row);
                const auto sample = row + 80 * (mask % 3);
                wr_long(&c, sample, image + 64);
                wr_long(&c, image + 64, held_image);
                wr_word(&c,sample+32,mask-40); wr_word(&c,sample+48,40-mask); wr_word(&c,sample+64,mask&1);
                wr_word(&c, fighter + P::ANI_SPEED, speed);
                wr_word(&c, fighter + P::OBJ_CONTROL, mask & 32 ? eq::display::M_FLIPH : 0);
                wr_word(&c, fighter + P::FACING_DIR, mask & 16 ? G::MOVE_RIGHT : G::MOVE_LEFT);
                if (id == 79) {
                    wr_long(&c, image, holder_image);
                    wr_long(&c, fighter + P::CUR_FRAME, holder_primary);
                    wr_long(&c, opponent + P::CUR_FRAME, 0x28173042);
                    for (auto frame : {holder_image, holder_primary, held_image}) {
                        wr_word(&c, frame - 16, mask & 1 ? 2 : 1);
                        wr_word(&c, frame, 112 + (frame - image) / 64);
                        wr_word(&c, frame + 32, frame == held_image ? 9u : 0xfffau);
                        wr_word(&c, frame + 48, 4 + (frame - image) / 256);
                        wr_word(&c, frame + 0xf0, 136);
                        wr_word(&c, frame + 0xf0 + 32, frame == holder_image ? 13 : 5);
                        wr_word(&c, frame + 0xf0 + 48, 0xfffbu);
                    }
                    word(pose_ticks); wide(image);
                }
                wide(table); word(mask%3); break;
            }
            case 64: {
                wr_long(&c, table + 32 * (mask % 9), mask & 16 ? 0 : secondary_script);
                unsigned child_frame = secondary_script;
                if (mask & 32) {
                    wr_word(&c, child_frame, 0x8000u | 98u);
                    wr_word(&c, child_frame + 16, 0xffecu);
                    child_frame += 32;
                }
                wr_word(&c, child_frame, 5);
                wr_long(&c, child_frame + 16, image);
                wr_long(&c, opponent + P::CUR_FRAME, 0x24681357);
                wide(table);
                break;
            }
            case 65: word(0x723e + mask); break;
            case 87: wide(sym("SUCIDE")); for (unsigned i=0;i<4;++i) word(mask+i); break;
            case 111: word(mask%5 - 2); break;
            case 102:
                wr_word(&c, fighter + P::OBJ_CONTROL, mask & 16 ? eq::display::M_FLIPH : 0);
                word(mask % 5); word(4 - mask % 5);
                word(mask & 4 ? N::ATM_CLOSEST : 1u - N::ATM_CLOSEST);
                break;
            case 50: case 19: case 129: word(mask%3 ? mask : -4); break;
            case 82: {
                const auto row = table + 32 * (mask % 9);
                wr_word(&c, row, mask & 32 ? 9u : 0xfff5u);
                wr_word(&c, row + 16, mask & 1 ? 3u : 0xfff9u);
                wide(mask & 16 ? table : 0u);
                break;
            }
            case 109:
                wr_word(&c, table + 16 * (mask % 9), mask & 16 ? 0x8001u : 0);
                wide(table);
                break;
            case 112: {
                constexpr unsigned modes[] = {0, 1, 2, 3, 0xffff};
                wide(mask & 16 ? 0xfffc8000u : 0x00038000u);
                word(modes[(mask / 16 + mask % 2) % std::size(modes)]);
                break;
            }
            case 67:
                word(mask % 3 == 0 ? 0 : mask % 3 == 1 ? 500 : 1000);
                wide(alternate);
                if (mask % 3 != 1) expected_branch = mask % 3 == 2;
                break;
            case 86:
                wr_word(&c, fighter + P::ANIMODE, N::MODE_FRICTION | N::MODE_STATUS);
                word((mask + 1) % 9);
                word(mask & 4 ? mask % 9 : (mask + 2) % 9);
                word((mask + 3) % 9);
                word(0xffff);
                break;
            case 92:
                wide(alternate);
                expected_branch = (mask & 1) != ((mask >> 1) & 1);
                break;
            case 103: word(9); word(7); word(mask & 8 ? 0 : 4); break;
            case 118: wide(table); break;
            case 119: case 120: {
                const auto [repeats, threshold] = comparisons[(mask / 4) % std::size(comparisons)];
                wr_word(&c, fighter + P::RPT_COUNT, static_cast<uint16_t>(repeats));
                word(static_cast<uint16_t>(threshold));
                wide(alternate);
                expected_branch = (repeats < threshold) == (id == 120);
                break;
            }
            case 130: wide(0x80010187u^(mask<<16)); break;
            }
            const auto after_frame = pos + 48;
            word(5); wide(image); pos=alternate; word(9); wide(image);
            c.r[A4] = script;
            const auto entry = sym("_next_command1");
            handler = rd_long(&c,sym("__blk185#ani_commands")+32*id);
            if (!entry || !handler || (m==&port && !register_anim(sym,error))) return 2;
            visits = 0; c.trace = observe;
            const auto done = sym("PRCSLP");
            if (!gsp_native_register(done,1,finish,"end of animation script")) return 2;
            gsp_call_profile profile{&code, [](void *user, uint32_t address) {
                auto &call = *static_cast<decltype(code) *>(user);
                if (address == call.target) ++call.calls;
            }};
            if (id == 30) c.call_profile = &profile;
            c.pc = entry;
            gsp_push(&c,done);
            const auto traps = c.traps, dispatches = c.sync_dispatches;
            gsp_run(&c,20000);
            if (id == 115) {
                const bool missing = mask % 3 == 0 && !(mask & 4);
                if (c.traps != traps + missing) return 1;
                if (m == &port && missing && (mask & 32)) {
                    if (c.sync_dispatches != dispatches) return 1;
                    ++direct_lockups;
                }
            }
            c.call_profile = nullptr;
            const bool ok = !c.stop && c.pc == done && gsp_native_find(done)->calls == 1;
            c.trace = nullptr;
            // A literal zero jumps to the empty handler within the interpreter block.
            const unsigned expected_visits = m == &orig && !literal_zero ? 1u : 0u;
            if (!ok || visits != expected_visits) {
                std::fprintf(stderr, "animation %u mask %u visits %u stop %d pc %08x sp %08x fault %08x\n",
                             id, mask, visits, c.stop, c.pc, c.r[SP], c.fault_pc);
                return m==&orig ? 2 : 1;
            }
            if ((id == 107 || id == 51) && (mask & 16)) {
                const auto expected = id == 107 ? alternate + 48 : after_frame;
                if (rd_long(&c, command_pc) != expected) {
                    std::fprintf(stderr, "animation %u mask %u wrote the wrong continuation\n", id, mask);
                    return 1;
                }
            }
            if (expected_branch.has_value()) {
                const auto expected = *expected_branch ? alternate + 48 : after_frame;
                if (rd_long(&c, command_pc) != expected) {
                    std::fprintf(stderr, "animation %u mask %u took the wrong branch: original=%d\n",
                                 id, mask, m == &orig);
                    return 1;
                }
                if (m == &orig) branch_outcomes[id][(mask & 2) != 0] |= *expected_branch ? 2u : 1u;
            }
            if (continuation) {
                const bool switches = id == 1 || id == 17 || id == 32 || id == 118;
                if (rd_long(&c, command_pc) != (switches ? alternate + 48 : after_frame) ||
                    rd_long(&c, base) != expected_base || rd_long(&c, inactive_base) != script + 512) {
                    std::fprintf(stderr, "animation %u mask %u chose the wrong cursor or base: original=%d\n",
                                 id, mask, m == &orig);
                    return 1;
                }
            }
            if (id == 28 && (rd_long(&c, command_pc) != script + 32 || rd_word(&c, count) != mask * 11))
                return 1;
            if (id == 73 && (rd_long(&c, command_pc) != script || !(rd_word(&c, c.r[A10]) & N::MODE_END)))
                return 1;
            if (id == 84 && mask >= 80 && rd_word(&c, sym("life_data") + L::PLT_LIFE) != 0)
                return 1;
            if (id == 86) {
                const auto expected = N::MODE_FRICTION | (mask & 4 ? N::MODE_STATUS : 0);
                if (rd_long(&c, command_pc) != after_frame || rd_word(&c, fighter + P::ANIMODE) != expected)
                    return 1;
            }
            if (id == 103) {
                const bool blocked = mask & 1;
                const bool hit = mask & 4;
                const auto ticks = blocked ? (mask & 8 ? 0u : 4u) : hit ? 9u : 5u;
                const auto pc = blocked || hit ? script + 64 : after_frame;
                if (rd_word(&c, count) != ticks || rd_long(&c, command_pc) != pc)
                    return 1;
            }
            if (id == 123 && rd_word(&c, sym("allow_offscrn")) != 80) return 1;
            if (id == 126 && (rd_word(&c, count) != 1 || rd_long(&c, command_pc) != script)) return 1;
            const auto differs = [&](uint32_t actual, uint32_t expected, const char *field) {
                if (actual == expected) return false;
                std::fprintf(stderr, "animation %u mask %u %s original=%d got %08x expected %08x\n",
                             id, mask, field, m == &orig, actual, expected);
                return true;
            };
            if (id == 30) {
                if (m == &port && differs(code.calls, mask < 32 ? 1u : 0u, "machine callback count")) return 1;
                if (mask >= 32 && mask < 64 && differs(rd_word(&c, sym("close_the_door")), 2, "coffin door")) return 1;
                if (mask >= 64 && differs(bool(rd_word(&c, fighter + P::ANIMODE) & N::MODE_STATUS),
                                           bool(mask & 12), "dead-or-dying status")) return 1;
            }
            if (id == 52 && differs(gsp_rd(&c, fighter + P::GETUP_TIME, 16), mask & 4 ? 77u : recovery_ticks, "getup time"))
                return 1;
            if (id == 56) {
                const auto life = rd_word(&c, sym("life_data") + L::PLT_LIFE);
                if (heal_amount == 9 ? life >= 96 : heal_amount ? life <= 96 : life != 96) {
                    std::fprintf(stderr, "animation 56 mask %u original=%d health %u after amount %04x\n",
                                 mask, m == &orig, life, heal_amount);
                    return 1;
                }
            }
            if (id == 66 && damage_profile >= 3) {
                const auto wake = damage_profile == 3 ? sym("FIRSTATT_MESS")
                                : damage_profile == 4 && (mask & 4) ? sym("BONUS_MESS") : 0;
                if (differs(rd_long(&c, fighter), wake ? health_child : 0, "award child") ||
                    (wake && differs(rd_long(&c, health_child + M::PWAKE), wake, "award wake")) ||
                    differs(rd_word(&c, sym("any_hits")), damage_profile == 5 ? 0u : 1u, "first hit")) return 1;
            }
            if (id == 76) {
                for (auto who : {opponent, opponent + M::SPRCSIZ}) {
                    const auto ticks = static_cast<int16_t>(recovery_ticks);
                    const bool chosen = who == recovery_target;
                    const auto expected = chosen && !(mask & 32) ? static_cast<unsigned>(ticks < 0 ? -ticks : ticks) : 77u;
                    if (differs(gsp_rd(&c, who + P::GETUP_TIME, 16), expected, "target getup time") ||
                        differs(rd_word(&c, who + P::DELAY_METER), chosen && ticks < 0 ? 0u : 400u, "target meter delay"))
                        return 1;
                }
            }
            if (id == 108) {
                const auto victim = mask & 32 ? 0u : opponent;
                const bool immobilized = !(mask & 20);
                if (differs(gsp_rd(&c, victim + P::IMMOBILIZE_TIME, 16), immobilized ? recovery_ticks : 77u, "immobilize time"))
                    return 1;
            }
            if (id == 116) {
                const auto initial_combo = mask & 8 ? 15u : 5u;
                if (differs(rd_word(&c, sym("life_data") + L::PLT_COMBO_SIZE), initial_combo + !(mask & 16), "combo meter"))
                    return 1;
            }
            if (id == 46) {
                const auto velocity = *expected_branch ? 0x6543u : mask & 4 ? 0u - slide_speed : slide_speed;
                if (rd_long(&c, fighter + P::OBJ_XVEL) != velocity) return 1;
            }
            if (id == 64) {
                const auto frame = mutual_link && !(mask & 16) ? 0x12345678u : 0x24681357u;
                if (rd_long(&c, opponent + P::CUR_FRAME) != frame) return 1;
            }
            if (id == 79) {
                const auto ticks = mutual_link ? (pose_ticks * (mask & 16 ? 320u : 192u)) >> 8 : 0x6a73u;
                const auto frame = mutual_link ? image + 1536 : 0x28173042u;
                if (rd_long(&c, command_pc) != script + 112 || rd_word(&c, count) != ticks ||
                    rd_long(&c, opponent + P::CUR_FRAME) != frame)
                    return 1;
            }
            if (id == 98) {
                const auto bound = static_cast<int16_t>(repeat);
                const auto chosen = gsp_rd(&c, fighter + P::RPT_COUNT, 16);
                const bool valid = bound < 0 ? chosen <= static_cast<uint32_t>(-bound)
                                             : chosen == repeat && rd_long(&c, sym("RAND")) == initial_random;
                if (!valid) return 1;
            }
            if (id == 114) {
                const bool announced = combo == 7 && !(mask & 48);
                const auto next = queue_next + 16 == queue_end ? queue_first : queue_next + 16;
                if (rd_long(&c, sym("NEXT_ANN_QUEUE")) != (announced ? next : queue_next) ||
                    (announced && rd_word(&c, queue_next) != eq::sound::HES_JUST_GONE_BERSERK) ||
                    rd_word(&c, opponent + P::IMMOBILIZE_TIME) != (mask & 1 ? 30u : 17u)) {
                    std::fprintf(stderr, "animation 114 mask %u queued the wrong voice or held the wrong fighter\n", mask);
                    return 1;
                }
            }
            if (id == 117 && gsp_rd(&c, fighter + P::ATTACK_TIME, 16) != ((tick + (duration > 0 ? duration : 30)) & 0xffffu))
                return 1;
            if (id == 41) {
                const auto side = (mask & 4) ? G::ROPE_RIGHT : G::ROPE_LEFT;
                for (unsigned bank : {G::ROPE_LEFT, G::ROPE_RIGHT}) {
                    const auto object = image + (bank + 1) * 512 + 256;
                    const auto expected = bank != side ? 0x779u : rope_depth == G::RZ_HIGH ? 0x15a9u : 0x346u + bank;
                    if (rd_word(&c, object + eq::display::OZPOS) != expected) return 1;
                }
            }
            if (id == 31 || id == 57) {
                const bool starts = id == 31 ? shake_ticks == 9 : !(mask & 4);
                const auto wake = sym(id == 31 ? "__blk111#shaker" : "dizzy_proc");
                if (rd_long(&c, fighter) != (starts ? new_process : 0) ||
                    (starts && rd_long(&c, new_process + M::PWAKE) != wake))
                    return 1;
            }
            if (id == 100) {
                const auto trail = rd_long(&c, fighter + P::SHADTRAIL_PROC);
                const auto expected = trail_case == 2 ? new_process : (trail_case == 3 || trail_case == 5) ? effect_process : 0;
                if (trail != expected || rd_long(&c, fighter) != expected) return 1;
                if (trail) {
                    const auto wake = sym(trail_case == 5 ? "PRCSLP" : "shadow_gen");
                    if (rd_long(&c, trail + M::PWAKE) != wake) return 1;
                    if (trail_case != 5 && (rd_long(&c, trail + M::PA8) != script + 16 ||
                                            rd_long(&c, trail + M::PA10) != c.r[A10] ||
                                            rd_long(&c, trail + M::PA11) != fighter))
                        return 1;
                }
            }
            if (id == 122 && (rd_long(&c, fighter) != new_process ||
                              rd_long(&c, new_process + M::PWAKE) != sym("MOVE_NAME_ANNC") ||
                              rd_long(&c, new_process + M::PA8) != fighter ||
                              rd_long(&c, new_process + M::PA10) != gsp_sext(name, 16)))
                return 1;
            if (has_ropes && id != 41 && !(mask & 64)) {
                const auto side = (rope_x >> 16) > R::RING_X_CENTER ? G::ROPE_RIGHT : G::ROPE_LEFT;
                unsigned expected = 1u << side;
                if (id == 77) expected |= 1u << G::ROPE_BACK;
                if (id == 36) expected = mask & 1 ? 0 : (1u << G::ROPE_BACK) |
                                                       (1u << (mask & 8 ? G::ROPE_LEFT : G::ROPE_RIGHT));
                if (id == 55) expected = mask & 9 ? 0 : 0xf;
                unsigned woke = 0;
                const auto wake = sym("new_command_wake");
                for (unsigned bank = 0; bank < rope_processes.size(); ++bank)
                    if (rd_long(&c, rope_processes[bank] + eq::mproc::PWAKE) == wake) woke |= 1u << bank;
                if (woke != expected) {
                    std::fprintf(stderr, "animation %u mask %u woke rope banks %x, expected %x\n", id, mask, woke, expected);
                    return 1;
                }
            }
            if (m==&orig) {
                const auto saved = rd_long(&c, command_pc);
                if (saved == script) wait_outcomes[id][(mask & 2) != 0] |= 1;
                if (saved == after_frame) wait_outcomes[id][(mask & 2) != 0] |= 2;
                if (id == 42 && (mask & 1) && !(mask & 24)) {
                    if (mask & 2) {
                        const auto announcer = opponent + eq::mproc::SPRCSIZ;
                        if (rd_word(&c,announcer+eq::mproc::PTIME) != 37) return 2;
                        ++skipped_announcers;
                    } else if (mask & 4) {
                        if (rd_word(&c,eq::mproc::PTIME) != 1) return 2;
                        ++pin_timer_writes;
                    }
                }
                children += id==87 && rd_long(&c,fighter)!=0;
                if (id==111) video_landings += std::any_of(m->fb.begin(),m->fb.end(),[](uint16_t v){return v!=0x5aa5;});
                waits += rd_long(&c,command_pc)==script;
                branches += rd_long(&c,command_pc)==alternate+48;
            }
        }
        bytes += unsigned(output[0].writes.size());
        missing_victims += unsigned(diagnostics[0].size());
        for (unsigned reg : {A2, A3, A11}) {
            if ((scratch & (1u << reg)) && port.cpu.r[reg] != register_seed + reg) {
                std::fprintf(stderr, "animation %u mask %u wrote scratch register %u\n", id, mask, reg);
                return 1;
            }
        }
        if (!machine_comparison::same(orig,port,256,scratch) || output[0].writes!=output[1].writes ||
            diagnostics[0]!=diagnostics[1] || ((id==42 || id==108 || id==111 || id==113 || id==115) && orig.fb!=port.fb)) {
            std::fprintf(stderr,"animation %u mask %u status %08x/%08x\n",id,mask,gsp_get_st(&orig.cpu),gsp_get_st(&port.cpu));
            if (diagnostics[0] != diagnostics[1]) {
                for (const auto &log : diagnostics) {
                    for (const auto &entry : log)
                        std::fprintf(stderr, "diagnostic %08x %08x %08x %08x %08x\n",
                                     entry[0], entry[1], entry[2], entry[3], entry[4]);
                }
            }
            ++mismatches;
        }
        ++cases;
    }
    if (mismatches) return 1;
    for (unsigned id : conditional_branches) {
        if (branch_outcomes[id][0] != 3 || branch_outcomes[id][1] != 3) {
            std::fprintf(stderr, "animation %u did not exercise both branches in both slots\n", id);
            return 2;
        }
    }
    for (unsigned id : {11,20,53,78,84,111,121}) {
        if (wait_outcomes[id][0] != 3 || wait_outcomes[id][1] != 3) {
            std::fprintf(stderr, "animation %u did not wait and resume in both slots\n", id);
            return 2;
        }
    }
    std::printf("%u animation scripts matched, %u retained PCs and %u branch frames\n",cases,waits,branches);
    std::printf("%u children, %u sound bytes, %u landings writing bitmap memory\n",children,bytes,video_landings);
    std::printf("%u missing combo victims used the diagnostic hook and %u completed directly\n", missing_victims, direct_lockups);
    std::printf("%u LOOP low-memory timer writes and %u active announcers skipped\n",pin_timer_writes,skipped_announcers);
    return pin_timer_writes && skipped_announcers && waits && branches && children && bytes && video_landings &&
           missing_victims && direct_lockups ? 0 : 2;
}

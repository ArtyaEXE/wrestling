#include "../machine_compare.h"
#include "game/life_data_state.h"
#include "xlat/eq.h"
#include <string_view>

namespace {
using namespace wwf;
using namespace game;
namespace L = eq::lifebar_asm;
namespace P = eq::mproc;
}

int check_combo()
{
    machine::Machine a, b, direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error)) return 2;
    unsigned runs = 0, children = 0, direct_runs = 0;
    for (auto name : {"ADD_TO_COMBO_COUNT", "SET_FLASHING", "CHECK_COMBO_GO"})
        for (unsigned player : {0u,1u,2u}) for (bool rumble : {false,true})
            for (unsigned amount : {0u,14u,15u,0xffffu}) for (unsigned mode = 0; mode < 6; ++mode) {
                const std::string_view action(name);
                for (auto *m : {&a,&b,&direct}) {
                    if (!m->load_state("ladder.state")) return 2;
                    auto &c = m->cpu;
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *n) { return m->symbol(n); };
                    gsp_set_st(&c, 0x30);
                    c.r[SP] = eq::sys::STCKST;
                    const auto procs = sym("PRCSTR"), maps = sym("meter_data"), first = sym("OBJSTR");
                    const auto parent = procs + player * P::PRCSIZ;
                    const auto free = procs + 4 * P::PRCSIZ;
                    c.r[A13] = parent;
                    c.r[A8] = parent;
                    c.r[A12] = parent + P::PRCSIZ - 32;
                    c.r[A10] = player;
                    c.r[A7] = 0x40;
                    c.r[A6] = 9;
                    c.r[A5] = 13;
                    wr_long(&c, sym("ACTIVE"), parent);
                    wr_long(&c, parent, 0);
                    const auto available = mode % 3;
                    wr_long(&c, sym("FREE"), available ? free : 0);
                    wr_long(&c, free, available > 1 ? free + P::PRCSIZ : 0);
                    wr_long(&c, free + P::PRCSIZ, 0);
                    for (unsigned i = 0; i < 3; ++i) {
                        const auto process = procs + i * P::PRCSIZ;
                        wr_long(&c, sym("process_ptrs") + i * 32, process);
                        wr_word(&c, process + eq::plyr::PLYRNUM, i);
                        wr_word(&c, process + eq::plyr::PLYR_SIDE, i & 1);
                        wr_word(&c, process + eq::plyr::COMBO_START, mode & 1 ? 0x40 : 0x10);
                        wr_word(&c, sym("life_data") + i * L::PLT_SIZE + L::PLT_COMBO_SIZE, i ? amount : amount ^ (player ? 3 : 0));
                    }
                    for (unsigned side = 0; side < 2; ++side) {
                        wr_long(&c, maps + side * L::MD_SIZE + L::MD_COMBO, first + side * eq::display::OBSIZ);
                        wr_word(&c, sym("COMBO_FLASH_FLAG") + side * 16, mode == 3);
                    }
                    wr_word(&c, sym("royal_rumble"), rumble);
                    wr_word(&c, sym("instant_combos_on"), mode >= 4);
                    if (m == &direct) {
                        bool ok;
                        if (action == "ADD_TO_COMBO_COUNT") {
                            ok = life_data_state::award_combo(&c,{parent,0,0x40,0,player,0});
                        } else if (action == "SET_FLASHING") {
                            ok = life_data_state::request_meter_flash(&c,parent,player,c.r[A11]);
                        } else {
                            ok = life_data_state::meter_ready(&c,parent) == (a.cpu.n == a.cpu.v);
                        }
                        if (!ok) return 1;
                        continue;
                    }
                    const auto entry = sym(name);
                    if (m == &b && (!register_combo_counter(sym,error) || !register_life_data(sym,error))) return 2;
                    if (!gsp_call(&c,entry)) return m == &a ? 2 : 1;
                    if (m == &b && !gsp_native_find(entry)->calls) return 2;
                    if (m == &a)
                        for (auto child = rd_long(&c,parent); child; child = rd_long(&c,child)) ++children;
                }
                if (!machine_comparison::same(a,b) || a.cmos != b.cmos ||
                    !machine_comparison::same(a,direct,256,UINT32_MAX,0) || a.cmos != direct.cmos) {
                    std::fprintf(stderr,"%s player %u rumble %d amount %x mode %u ST %08x/%08x CMOS %d\n",
                                 name,player,rumble,amount,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),a.cmos==b.cmos);
                    return 1;
                }
                ++runs;
                ++direct_runs;
            }
    if (!children) return 2;
    std::printf("%u combo awards, checks and flash requests matched including %u direct calls and %u child processes\n",
                runs,direct_runs,children);
    return 0;
}

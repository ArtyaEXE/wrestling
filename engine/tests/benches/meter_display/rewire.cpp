#include "../machine_compare.h"
#include "game/lifebar.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace L = eq::lifebar_asm;
namespace D = eq::display;
using Diagnostic = std::array<uint32_t, 2>;
std::vector<Diagnostic> *diagnostics;
int observe(gsp_t *c)
{
    diagnostics->push_back({c->r[A1], c->r[A2]});
    return 0; // Run the original logger.
}
}

int check_rewire()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto baseline = a.ram;
    unsigned cases = 0, diagnostics_count = 0, children = 0, removed = 0;
    for (unsigned side : {0u, 1u}) for (unsigned player : {0u, 1u, 2u, 3u, 6u})
        for (unsigned size : {0u, 1u, 14u, 15u, 16u, 17u})
            for (unsigned mode = 0; mode < 32; ++mode) {
                std::vector<Diagnostic> logs[2];
                for (auto *m : {&a, &b}) {
                    m->ram = baseline; game_ram_bytes = m->ram.data(); gsp_native_clear();
                    auto &c = m->cpu;
                    auto sym = [&](const char *n){ return m->symbol(n); };
                    gsp_set_st(&c, mode & 1 ? 0xf0000030 : 0x30);
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x203cd100 + i;
                    c.r[SP] = eq::sys::STCKST; c.r[A0] = side; c.r[A1] = player;
                    c.r[A13] = rd_long(&c, sym("ACTIVE"));
                    c.r[A12] = c.r[A13] + eq::mproc::PRCSIZ - 32;
                    const auto next = rd_long(&c, c.r[A13]), slot = rd_long(&c, sym("FREE"));
                    if (!slot || !next) return 2;
                    wr_word(&c, next + eq::mproc::PROCID, eq::game::FLASH_COMBO_PID + side);
                    if (mode & 8) wr_long(&c, sym("FREE"), 0);
                    if (mode & 16) wr_long(&c, sym("OFREE"), 0);
                    const auto process = sym("SPRCSTR") + 2 * eq::mproc::SPRCSIZ;
                    const auto combo = sym("OBJSTR") + 18 * D::OBSIZ, name = combo + D::OBSIZ;
                    const auto meter = sym("meter_data") + side * L::MD_SIZE;
                    wr_long(&c, sym("process_ptrs") + player * 32, process);
                    wr_word(&c, process + eq::plyr::WRESTLERNUM, player + side);
                    wr_word(&c, process + eq::plyr::PLYRNUM, player);
                    wr_long(&c, meter + L::MD_NAME, name); wr_long(&c, meter + L::MD_COMBO, combo);
                    wr_word(&c, sym("life_data") + player * L::PLT_SIZE + L::PLT_COMBO_SIZE, size);
                    // A fresh palette upload can overwrite A14 in the queue. The cache hit keeps the side's flip mask.
                    if (mode & 8) wr_long(&c, sym("PALRAM") + 5 * 32, sym("SUPER_P"));
                    wr_word(&c, sym("instant_combos_on"), mode & 1);
                    wr_word(&c, sym("COMBO_FLASH_FLAG") + side * 16, (mode & 2) != 0);
                    wr_word(&c, sym("royal_rumble"), mode & 4);
                    wr_word(&c, sym("index1"), player); wr_word(&c, sym("index2"), 9 - player);
                    diagnostics = &logs[m == &b];
                    if ((m == &b && !register_meter_display(sym, error)) ||
                        !gsp_native_register(sym("ERRORLOG"), 1, observe, "meter diagnostics")) return 2;
                    if (!call(&c, sym("rewire_meter"))) return m == &a ? 2 : 1;
                    if (m == &b && !gsp_native_find(sym("rewire_meter"))->calls) return 2;
                    if (m == &a) {
                        const auto head = rd_long(&c, c.r[A13]);
                        if (head == slot) ++children;
                        if (head != next && head != slot) ++removed;
                    }
                }
                if (!machine_comparison::same(a,b) || logs[0] != logs[1] || a.cmos != b.cmos) {
                    std::fprintf(stderr, "meter side %u player %u combo %u mode %u diagnostics %zu/%zu flags %08x/%08x\n",
                                 side, player, size, mode, logs[0].size(), logs[1].size(), gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    if (!logs[0].empty() && !logs[1].empty())
                        std::fprintf(stderr, "first diagnostic %08x/%08x code %u/%u\n", logs[0][0][0], logs[1][0][0],
                                     logs[0][0][1], logs[1][0][1]);
                    return 1;
                }
                diagnostics_count += unsigned(logs[0].size()); ++cases;
            }
    std::printf("%u meter updates matched with %u diagnostics, %u flash creations and %u removals\n",
                cases, diagnostics_count, children, removed);
    return diagnostics_count && children && removed ? 0 : 2;
}

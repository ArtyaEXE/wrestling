#include "../machine_compare.h"
#include "game/lifebar.h"
#include "xlat/eq.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace L = eq::lifebar_asm;
unsigned boundary;
int sleeping(gsp_t *c) { boundary = 1; c->pc = kGspBack; return 1; }
int retired(gsp_t *c) { boundary = 2; c->pc = kGspBack; return 1; }
}

int check_modes()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto baseline = a.ram;
    constexpr std::array<const char *, 4> entries{"rewire_monitor", "__blk276#loop", "__blk276#rloop", "__blk276#bloop"};
    unsigned cases = 0, sleeps = 0, exits = 0, rewires = 0;
    for (unsigned path = 0; path < entries.size(); ++path) for (unsigned variant = 0; variant < 16; ++variant)
        for (unsigned phase = 0; phase < 8; ++phase) {
            unsigned original_boundary = 0;
            for (auto *m : {&a, &b}) {
                m->ram = baseline;
                auto &c = m->cpu;
                auto sym = [&](const char *n){ return m->symbol(n); };
                gsp_native_clear(); game_ram_bytes = m->ram.data();
                gsp_set_st(&c, phase & 1 ? 0xf0000030 : 0x30);
                for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = 0x1200a500u + reg;
                c.r[SP] = eq::sys::STCKST;
                c.r[A13] = sym("PRCSTR");
                const auto roster = sym("process_ptrs"), wrestlers = sym("SPRCSTR");
                for (unsigned n = 0; n < eq::game::NUM_WRES; ++n) {
                    auto proc = wrestlers + n * eq::mproc::SPRCSIZ;
                    const bool absent = path == 0 && (phase == 7 || (phase == 6 && n < 6));
                    wr_long(&c, roster + n * 32, absent ? 0 : proc);
                    wr_word(&c, proc + P::PLYRNUM, n); wr_word(&c, proc + P::PLYR_SIDE, n & 1);
                    wr_word(&c, proc + P::CLOSEST_NUM, phase & 1 ? 2 : 3);
                    wr_word(&c, proc + P::WRESTLERNUM, 2 + n);
                    wr_word(&c, proc + P::PLYRMODE, variant & (1u << n) ? P::MODE_DEAD : 0);
                    wr_word(&c, sym("life_data") + n * L::PLT_SIZE + L::PLT_COMBO_SIZE, n);
                }
                const bool buddy = path == 3 || (!path && phase < 6 && (variant & 1));
                const bool rumble = path == 2 || (!path && phase < 6 && (variant & 2));
                wr_word(&c, sym("buddy_mode_on"), buddy); wr_word(&c, sym("royal_rumble"), rumble);
                wr_word(&c, sym("PSTATUS"), phase == 2 ? 3 : 1); wr_word(&c, sym("NUM_OPPS"), phase == 3 ? 1 : 3);
                wr_word(&c, sym("instant_combos_on"), 0);
                const auto meter = sym("meter_data");
                for (unsigned side = 0; side < 2; ++side) {
                    auto name = sym("OBJSTR") + (8 + side * 2) * eq::display::OBSIZ;
                    wr_long(&c, meter + side * L::MD_SIZE + L::MD_NAME, name);
                    wr_long(&c, meter + side * L::MD_SIZE + L::MD_COMBO, name + eq::display::OBSIZ);
                    wr_word(&c, meter + side * L::MD_SIZE, 0xff);
                    wr_word(&c, sym("COMBO_FLASH_FLAG") + side * 16, 0);
                }
                c.r[A10] = 1; c.r[A11] = phase % 4;
                c.r[A9] = path == 2 ? 2 + (phase & 1) : 1 + (phase & 2);
                c.r[A8] = path == 2 ? phase : phase & 2;
                uint32_t last = variant & 1 ? 0x7fffffe6u : variant & 2 ? 0xffffffe6u : 400;
                wr_long(&c, sym("__blk276#LAST_REWIRE"), last);
                wr_long(&c, sym("PCNT"), last + 24 + (variant >> 2));
                if ((m == &b && !register_meter_watch(sym, error)) ||
                    !gsp_native_register(sym("PRCLSP"), 1, sleeping, "observe meter sleep") ||
                    !gsp_native_register(sym("SUCIDE"), 1, retired, "observe meter exit")) return 2;
                boundary = 0;
                const auto entry = sym(entries[path]);
                if (!gsp_run_until(&c, entry, kGspBack)) {
                    std::fprintf(stderr,"meter path %u variant %u phase %u stopped at %08x\n",path,variant,phase,c.fault_pc);
                    return m == &a ? 2 : 1;
                }
                if (!boundary || (m == &b && !gsp_native_find(entry)->calls)) return 2;
                if (m == &b && boundary != original_boundary) return 1;
                if (m == &a) {
                    original_boundary = boundary;
                    sleeps += boundary == 1; exits += boundary == 2;
                    for (unsigned side = 0; side < 2; ++side)
                        rewires += rd_word(&c, meter + side * L::MD_SIZE) != 0xff;
                }
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "meter path %u variant %u phase %u flags %08x/%08x\n",
                             path, variant, phase, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu)); return 1;
            }
            ++cases;
        }
    if (!exits || !sleeps || !rewires) return 2;
    std::printf("%u meter polls and starts, %u sleeps, %u exits and %u display changes matched\n",
                cases, sleeps, exits, rewires);
    return 0;
}

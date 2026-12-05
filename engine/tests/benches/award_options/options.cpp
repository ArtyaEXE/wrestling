#include "../machine_compare.h"
#include "game/award_icons.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_award_options(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
uint32_t next;
int paused(gsp_t *c) { next = gsp_pop(c); c->pc = kGspBack; return 1; }
int ended(gsp_t *c) { next = 0; c->pc = kGspBack; return 1; }

int check_flash_on_entry(machine::Machine &original, machine::Machine &port, std::string &error)
{
    for (bool instant : {false, true}) for (unsigned flashing = 0; flashing < 4; ++flashing) {
        for (auto *m : {&original, &port}) {
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            auto &c = m->cpu;
            auto sym = [&](const char *name) { return m->symbol(name); };
            c.r[SP] = eq::sys::STCKST;
            gsp_set_st(&c, 0x30);
            if (!call(&c, sym("process_init"))) return 2;
            c.r[A13] = sym("ACTIVE");
            wr_word(&c, sym("do_show_options"), 1);
            const auto flags = sym("COMBO_FLASH_FLAG");
            for (unsigned side = 0; side < 2; ++side) {
                const auto fighter = sym("SPRCSTR") + side * eq::mproc::SPRCSIZ;
                wr_long(&c, sym("process_ptrs") + side * 32, fighter);
                wr_word(&c, fighter + eq::plyr::PLYR_SIDE, side);
                wr_long(&c, sym(side ? "p2powerup_request" : "p1powerup_request"),
                        instant ? eq::game::COMBOS_ON : 0);
                wr_word(&c, flags + side * 16, (flashing >> side) & 1u);
            }
            if (m == &port && (!register_award_options(sym, error) || !register_award_display_data(sym, error))) return 2;
            if (!gsp_native_register(sym("PRCSLP"), 1, paused, "pause")) return 2;
            const auto entry = sym("show_options");
            if (!gsp_run_until(&c, entry, kGspBack) || next != sym("AWARD::__blk510.no.wake")) return 1;
            for (unsigned side = 0; side < 2; ++side)
                if (rd_word(&c, flags + side * 16) != uint32_t(instant || (flashing & (1u << side)))) return 1;
            if (m == &port && !gsp_native_find(entry)->calls) return 2;
        }
        if (!machine_comparison::same(original, port)) {
            std::fprintf(stderr, "show_options instant combos %d flash mask %u\n", instant, flashing);
            return 1;
        }
    }
    std::puts("Eight show-options entries match combo flash flags and scheduled tasks");
    return 0;
}
}

int check_options()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (unsigned player : {0u,1u}) for (unsigned present : {0u,1u,2u,3u})
        for (auto mask : {0u, 1u, 0x80u, 0x5au, 0xffu, 0x100u}) for (bool waiting : {false,true}) {
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state")) return 2;
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                c.st_rest &= ~GSP_ST_IE;
                c.r[A8] = player;
                c.r[A13] = m->symbol("PRCSTR");
                c.r[A12] = c.r[SP] - 0x1800;
                wr_word(&c, m->symbol("PSTATUS"), present);
                wr_word(&c, m->symbol("in_finish_move"), waiting);
                const auto requests = m->symbol("p1powerup_request");
                wr_long(&c, requests + player*32, mask);
                wr_long(&c, requests + (1-player)*32, mask ^ 0xff);
            }
            auto entry = a.symbol("show_player_options");
            for (unsigned tick = 0; entry && tick < 13; ++tick) {
                uint32_t expected = 0;
                for (auto *m : {&a, &b}) {
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto &c = m->cpu;
                    auto sym = [&](const char *name){ return m->symbol(name); };
                    if ((m == &b && !register_award_options(sym, error)) ||
                        !gsp_native_register(sym("PRCSLP"), 1, paused, "pause") ||
                        !gsp_native_register(sym("SUCIDE"), 1, ended, "finished")) return 2;
                    if (tick == 2) wr_word(&c, sym("in_finish_move"), 0);
                    wr_word(&c, sym("show_options_die"), tick > 8);
                    if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                    if (m == &a) expected = next;
                    else if (!gsp_native_find(entry) || !gsp_native_find(entry)->calls || expected != next) return 1;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr, "option player %u PSTATUS %u mask %02x waiting %d step %u ST %08x/%08x\n",
                                 player, present, mask, waiting, tick, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                entry = expected;
            }
            if (entry) return 2;
        }
    return check_flash_on_entry(a, b, error);
}

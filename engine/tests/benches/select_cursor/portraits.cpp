#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game {
bool register_select_cursor(const SymbolLookup &, std::string &);
}

int check_portraits()
{
    using namespace wwf;
    using namespace game;
    machine::Machine orig, cpp;
    std::string error;
    if (!orig.init("../../xlat", error) || !cpp.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return orig.symbol(s); };
    for (unsigned player : {0u, 1u}) {
        const auto proc = sym("PRCSTR"), name = proc + 0x140, pieces = proc + 0x170;
        for (auto *m : {&orig, &cpp}) {
            if (!m->load_state("ladder.state")) return 2;
            gsp_native_clear();
            game_ram_bytes = m->ram.data();
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A13] = proc;
            c.r[A10] = player;
            c.r[A9] = rd_long(&c, sym("__blk260#info") + 32 * player);
            if (!call(&c, sym("BEGINOBJ_TBL"), {{A0, rd_long(&c, c.r[A9] + 0x80)}})) return 2;
            wr_long(&c, name, c.r[A8]);
            // A fresh streak resets the player's previous award count while drawing the portrait.
            wr_word(&c, sym(player ? "p2winstreak" : "p1winstreak"), 0);
            wr_word(&c, sym(player ? "p2oldwinstreak" : "p1oldwinstreak"), 0);
            wr_long(&c, sym(player ? "p2icon_total" : "p1icon_total"), 3);
            for (unsigned i = 0; i < 8; ++i) wr_long(&c, pieces + i * 32, 0);
        }
        for (unsigned slot = 0; slot < 8; ++slot) {
            for (auto *entry : {"__blk260#draw_mugshot", "__blk260#update_name", "__blk260#erase_mugshot"}) {
                for (auto *m : {&orig, &cpp}) {
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    if (m == &cpp && !register_select_cursor(sym, error)) return 2;
                    m->cpu.r[A11] = slot;
                    if (!call(&m->cpu, sym(entry))) return 2;
                    if (m == &cpp && !gsp_native_find(sym(entry))->calls) return 2;
                }
                const auto &a = orig.cpu, &b = cpp.cpu;
                const auto sp = (a.r[SP] - machine::kRamBase) / 8;
                const auto same = [&](size_t first, size_t last) {
                    auto diff = std::mismatch(orig.ram.begin() + first, orig.ram.begin() + last, cpp.ram.begin() + first);
                    if (diff.first == orig.ram.begin() + last) return true;
                    std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8 * (diff.first - orig.ram.begin())), *diff.first, *diff.second);
                    return false;
                };
                if (!same(0, sp - 256) || !same(sp, orig.ram.size()) || orig.hcount_seed != cpp.hcount_seed ||
                    !std::equal(a.r, a.r + 32, b.r) || gsp_get_st(&a) != gsp_get_st(&b)) {
                    std::fprintf(stderr, "%s player=%u slot=%u status=%x/%x\n", entry, player, slot, gsp_get_st(&a), gsp_get_st(&b));
                    for (int reg = 0; reg < 32; ++reg) if (a.r[reg] != b.r[reg])
                        std::fprintf(stderr, "reg %d %08x/%08x\n", reg, a.r[reg], b.r[reg]);
                    return 1;
                }
            }
        }
    }
    std::puts("48 draws, name changes and removals match on the original object lists");
    return 0;
}

#include "../machine_compare.h"
#include "game/high_scores.h"
#include "xlat/eq.h"
#include <cstdio>
#include <functional>

namespace wwf::game {
bool register_score_tables(const native::SymbolLookup &, std::string &);
}

// The high score table routines against the translated HSTD.ASM: the letter check, where a score lands (both level
// routines and CHECK_SCORE with its level dispatch), the entry comparison, the icon count, and ADD_ENTRY/TAG_ENTRY
// writing into the tables. Every case starts from the recorded ladder game state; RAM, CMOS, registers and flags are
// compared.
namespace {
using namespace wwf;
using namespace game;

constexpr uint32_t kLevel = 144;  // the process's STRUCTPD level routine slot
}  // namespace

int check_tables()
{
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto self = original.symbol("SPRCSTR");
    const auto initials_at = self + 0x600;
    const char *const tables[] = {"PIN_SPEED_TAB", "STREAK_TAB", "BEATEN_TAB", "INTER_TAB", "TAG_TAB"};
    const char *const levels[] = {"FIND_HIGH_TABLE_LEVEL", "FIND_LOW_TABLE_LEVEL"};
    unsigned cases = 0;

    auto run = [&](const char *entry, const std::function<void(machine::Machine &)> &seed) -> int {
        for (auto *m : {&original, &port}) {
            if (!m->load_state("ladder.state")) {
                std::fprintf(stderr, "%s: cannot load ladder.state\n", entry);
                return 2;
            }
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            seed(*m);
            const SymbolLookup symbols = [&](const char *name) { return m->symbol(name); };
            if (m == &port && !register_score_tables(symbols, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                return 2;
            }
            const auto address = m->symbol(entry);
            if (!address || !call(&c, address)) {
                std::fprintf(stderr, "%s: call failed on the %s machine (ST %08x, stop %d)\n", entry,
                             m == &port ? "port" : "original", gsp_get_st(&c), c.stop);
                return m == &port ? 1 : 2;
            }
            if (m == &port) {
                const auto *native = gsp_native_find(address);
                if (!native || !native->calls) {
                    std::fprintf(stderr, "%s at %08x: native %p calls %u\n", entry, address,
                                 static_cast<const void *>(native), native ? native->calls : 0u);
                    return 2;
                }
            }
        }
        game_ram_bytes = original.ram.data();
        if (!machine_comparison::same(original, port) || original.cmos != port.cmos) {
            std::fprintf(stderr, "%s: ST %08x/%08x\n", entry, gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
            return 1;
        }
        ++cases;
        return 0;
    };

    // VERIFY_LETTER: every 8-bit code, plus codes the mask trims.
    for (uint32_t code = 0; code <= 256; ++code) {
        const auto result = run("VERIFY_LETTER", [&](machine::Machine &m) { m.cpu.r[A0] = code; });
        if (result) return result;
    }

    for (const char *table : tables) {
        if (!original.load_state("ladder.state")) return 2;
        game_ram_bytes = original.ram.data();
        const auto descriptor = original.symbol(table);
        if (!descriptor) return 2;
        const auto base = rd_long(&original.cpu, descriptor);
        const auto last = rd_word(&original.cpu, descriptor + 0x20);
        if (!last) return 2;
        const auto place1 = rd_long(&original.cpu, base + eq::link::HS_SIZE);
        const auto placelast = rd_long(&original.cpu, base + last * eq::link::HS_SIZE);
        const uint32_t scores[] = {0u, place1 - 1, place1, place1 + 1, placelast, ~0u};

        const auto high_level = original.symbol(levels[0]);
        const auto low_level = original.symbol(levels[1]);
        if (!high_level || !low_level) return 2;
        for (const char *entry : levels)
            for (uint32_t score : scores) {
                const auto result = run(entry, [&](machine::Machine &m) {
                    auto &c = m.cpu;
                    c.r[A8] = descriptor;
                    c.r[A0] = score;
                    c.r[A1] = 0x1234u;
                    c.r[A2] = 0x5678u;
                    c.r[A3] = 0x9ABCu;
                });
                if (result) return result;
            }

        for (const uint32_t level_address : {low_level, high_level})
            for (uint32_t score : scores) {
                const auto result = run("CHECK_SCORE", [&](machine::Machine &m) {
                    auto &c = m.cpu;
                    c.r[A13] = self;
                    wr_long(&c, self + eq::mproc::PDATA + kLevel, level_address);
                    c.r[A8] = descriptor;
                    c.r[A0] = score;
                    c.r[A2] = 0x5678u;
                });
                if (result) return result;
            }

        for (uint32_t index : {1u, 2u, last}) {
            const auto row = base + index * eq::link::HS_SIZE;
            for (unsigned kind : {0u, 1u, 2u}) {
                const auto result = run("COMPARE_INITIALS", [&](machine::Machine &m) {
                    auto &c = m.cpu;
                    for (unsigned i = 0; i < 5; ++i)
                        wr_word(&c, initials_at + i * 8, rd_word(&c, row + 32 + i * 8));
                    if (kind == 1) wr_word(&c, initials_at + 16, rd_word(&c, initials_at + 16) + 1);
                    if (kind == 2) wr_long(&c, initials_at, 0);
                    c.r[A8] = descriptor;
                    c.r[A1] = initials_at;
                });
                if (result) return result;
            }

            for (const char *entry : {"ADD_ENTRY", "TAG_ENTRY"})
                for (uint32_t score : {0u, rd_long(&original.cpu, row), ~0u}) {
                    const auto result = run(entry, [&](machine::Machine &m) {
                        auto &c = m.cpu;
                        for (unsigned i = 0; i < 5; ++i)
                            wr_word(&c, initials_at + i * 8, rd_word(&c, row + 32 + i * 8));
                        c.r[A13] = self;
                        wr_long(&c, self + eq::mproc::PDATA + kLevel, high_level);
                        c.r[A8] = descriptor;
                        c.r[A0] = score;
                        c.r[A1] = initials_at;
                    });
                    if (result) return result;
                }

            const auto result = run("TEST_NUM_ICON", [&](machine::Machine &m) {
                auto &c = m.cpu;
                c.r[A8] = descriptor;
                c.r[A9] = rd_long(&c, descriptor);
                c.r[A10] = rd_word(&c, descriptor + 0x20);
                c.r[A7] = 0x100u;
                c.r[A0] = index;
            });
            if (result) return result;
        }
    }

    std::printf("%u score table cases matched (every letter code, both level routines, the last visible place, "
                "initials and icons, entries written into all five tables)\n", cases);
    return 0;
}

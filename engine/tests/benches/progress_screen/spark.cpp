#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

int check_spark()
{
    using namespace wwf;
    using namespace wwf::game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    if (!native::register_all(sym, error)) return 2;
    const int registered = wwf::game::native_count();
    const auto table = sym("RANDOM_SPARK_TAB"), slots = sym("PAL_BLOC_START");
    auto &c = m.cpu;
    std::array<bool, 14> seen{};
    unsigned cases = 0;
    for (unsigned seed = 0; seed < 24; ++seed) {
        for (unsigned reserved : {0u, 25u, 26u}) {
            std::vector<uint8_t> expected;
            std::array<uint32_t, 5> result{};
            for (bool cpp : {false, true}) {
                if (!m.load_state("ladder.state")) return 2;
                c.st_rest &= ~GSP_ST_IE;
                c.r[A13] = rd_long(&c, sym("process_ptrs"));
                c.r[A12] = rd_long(&c, c.r[A13] + eq::mproc::PSPTR);
                const auto next_process = rd_long(&c, c.r[A13]);
                const auto sp = c.r[SP];
                wr_long(&c, sym("RAND"), (seed + 1) * 0x9e3779b9u);
                m.hcount_seed = seed;
                for (unsigned i = 0; i < 26; ++i) wr_long(&c, slots + i * 64, i < reserved ? slots + i * 64 : 0);
                wwf::game::set_native_count(cpp ? registered : 0);
                if (!gsp_call(&c, sym("CREATE_BITS")) || c.r[SP] != sp) return 1;
                auto child = rd_long(&c, c.r[A13]);
                for (unsigned i = 40; i > 0; --i) {
                    if (child == next_process || child < machine::kRamBase || child >= machine::kRamEnd) return 1;
                    const auto data = child + eq::mproc::PDATA;
                    const auto block = sym("PROG_BLOC_START") + (14 + i - 1) * 192;
                    if (rd_long(&c, data + 32) != block || rd_word(&c, data + 96) != 2) return 1;
                    const auto script = rd_long(&c, data + 64);
                    bool found = false;
                    for (unsigned n = 0; n < seen.size(); ++n) {
                        if (script == rd_long(&c, table + n * 128 + 32)) {
                            seen[n] = true;
                            found = true;
                        }
                    }
                    if (!found) return 1;
                    child = rd_long(&c, child);
                }
                if (child != next_process) return 1;
                auto ram = m.ram;
                const auto end = (sp - machine::kRamBase) / 8;
                std::fill(ram.begin() + end - 1024, ram.begin() + end, 0); // discarded CALL and PUSH slots
                std::array<uint32_t, 5> actual{c.r[A8], c.r[A9], c.r[A10], c.r[A11], m.hcount_seed};
                if (cpp && (ram != expected || actual != result || !gsp_native_find(sym("CREATE_BITS"))->calls)) {
                    std::fprintf(stderr, "chip burst mismatch: seed=%u occupied slots=%u\n", seed, reserved);
                    return 1;
                }
                expected = std::move(ram);
                result = actual;
            }
            ++cases;
        }
    }
    if (!std::all_of(seen.begin(), seen.end(), [](bool value) { return value; })) return 1;
    std::printf("%u chip bursts matched all 40 child processes, 14 scripts, palette slots and RNG\n", cases);
    return 0;
}

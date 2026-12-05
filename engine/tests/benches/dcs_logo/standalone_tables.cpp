#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>
#include <fstream>

namespace wwf::game {
bool register_dcs_logo(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace wwf::game;

uint32_t resumed_from = 0, delay = 0;
int catch_sleep(gsp_t *c)
{
    resumed_from = gsp_pop(c);
    delay = c->r[A0];
    c->pc = kGspBack;
    return 1;
}

uint64_t hash_range(uint64_t hash, const std::vector<uint8_t> &ram, size_t first, size_t end)
{
    for (auto index = first; index < end; ++index) hash = (hash ^ ram[index]) * 1099511628211ull;
    return hash;
}
} // namespace

bool check_standalone_logo_tables(bool reference)
{
    std::fstream stream("dcs_logo_tables.trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    machine::Machine board;
    std::string error;
    if (!stream || !board.init("../../xlat", error)) return false;
    const SymbolLookup sym = [&](const char *name) { return board.symbol(name); };
    const auto table = sym("DCS_BIT_TABLE"), sleeper = sym("PRCSLP");
    const auto packed_image = table - 0x18000;
    unsigned cases = 0;
    for (bool fall : {false, true}) for (auto seed : {0u, 0x56789abcu, ~0u}) {
        const auto entry = sym(fall ? "ATTRACT::loop_it.wake2" : "ATTRACT::NO_BANG.wake");
        for (unsigned shift : {0u, 1u, 3u, 12u}) for (bool interrupt : {false, true}) {
            if (!board.load_state("ladder.state")) return false;
            game_ram_bytes = board.ram.data();
            gsp_native_clear();
            if (!reference && !register_dcs_logo(sym, error)) return false;
            if (!gsp_native_register(sleeper, 1, catch_sleep, "pause after logo table")) return false;
            auto *c = &board.cpu;
            c->trace = nullptr;
            gsp_set_st(c, 0x30 | (interrupt ? GSP_ST_IE : 0));
            c->c = seed & 1;
            c->r[SP] -= 32 * shift;
            const auto stack = c->r[SP];
            const auto sprite = rd_long(c, sym("OBJLST"));
            if (!sprite) return false;
            c->r[A8] = sprite;
            for (unsigned bit = 0; bit < 0x18000; bit += 32)
                wr_long(c, packed_image + bit, seed ^ (bit * 0x81741u));
            wr_long(c, sprite + eq::display::OSAG, packed_image + shift - eq::sys::IROM);
            wr_long(c, sym("RAND"), seed);
            board.hcount_seed = seed ^ 0x123u;
            board.dma[1] = 0x9016;
            board.dma[2] = 0x9234;
            resumed_from = delay = 0;
            if (reference) {
                if (!gsp_run_until(c, entry, kGspBack)) return false;
            } else {
                const auto *registered = gsp_native_find_entry(entry);
                if (!registered || !registered->fn(c) || c->pc != sleeper) return false;
                catch_sleep(c);
            }
            if (c->r[SP] != stack || delay != 1 || !resumed_from) return false;
            const auto stack_byte = (stack - machine::kRamBase) / 8;
            const auto ram = machine_comparison::ram_image(board);
            const auto ram_hash = hash_range(14695981039346656037ull, ram, 0, stack_byte - 256);
            const std::array<uint64_t, 9> observed{
                hash_range(ram_hash, ram, stack_byte, ram.size()), board.hcount_seed,
                rd_long(c, sym("RAND")), resumed_from, c->r[A8], c->r[A9], c->r[A10], c->r[A11], gsp_get_st(c)};
            if (reference) {
                if (!stream.write(reinterpret_cast<const char *>(observed.data()), sizeof(observed))) return false;
            } else {
                std::array<uint64_t, 9> expected{};
                if (!stream.read(reinterpret_cast<char *>(expected.data()), sizeof(expected)) || expected != observed) {
                    std::fprintf(stderr, "DCS table phase=%s seed=%08x shift=%u IE=%d\n",
                                 fall ? "fall" : "spin", seed, shift, interrupt);
                    for (size_t field = 0; field < observed.size(); ++field)
                        if (observed[field] != expected[field])
                            std::fprintf(stderr, "  field %zu %llx != %llx\n", field,
                                         static_cast<unsigned long long>(observed[field]),
                                         static_cast<unsigned long long>(expected[field]));
                    return false;
                }
            }
            ++cases;
        }
    }
    if (!reference) std::printf("%u populated DCS tables matched work RAM, RNG and the process wake\n", cases);
    return true;
}

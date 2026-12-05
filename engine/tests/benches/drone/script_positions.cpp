#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <set>
#include <vector>

namespace wwf::game { bool register_drone_ai(const SymbolLookup &, std::string &); }

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace R = eq::ring;

void prepare(machine::Machine &m, unsigned trial)
{
    auto &c = m.cpu;
    const auto me = m.symbol("SPRCSTR"), opponent = me + eq::mproc::SPRCSIZ;
    std::fill_n(m.ram.begin() + (me - machine::kRamBase) / 8, 2 * eq::mproc::SPRCSIZ / 8, 0);
    uint32_t seed = trial + 1;
    auto pick = [&](unsigned n) { seed = 1664525u * seed + 1013904223u; return (seed >> 12) % n; };
    gsp_set_st(&c, 0x30);
    for (unsigned i = 0; i < 32; ++i) c.r[i] = i + 32;
    c.r[A9] = kGspBack;
    c.r[A13] = me;
    c.r[A8] = opponent;
    c.r[SP] = eq::sys::STCKST;
    const uint32_t modes[] = {0, P::MODE_BLOCK, P::MODE_RUNNING, P::MODE_BOUNCING,
                              P::MODE_ONGROUND, P::MODE_ONTURNBKL, P::MODE_INAIR2, P::MODE_HEADHELD};
    c.r[B0 + 3] = pick(3);
    c.r[B0 + 6] = modes[pick(8)];
    c.r[B0 + 7] = modes[pick(8)];
    const uint32_t x[] = {R::RING_X_CENTER, R::RING_X_CENTER + 260, R::RING_X_CENTER - 260,
                          R::RING_X_CENTER + 32, R::RING_X_CENTER - 350};
    const auto z = R::RING_Z_CENTER + pick(3) * 30;
    for (auto player : {me, opponent}) {
        wr_word(&c, player + P::OBJ_XPOSINT, x[pick(5)]);
        wr_word(&c, player + P::OBJ_ZPOSINT, trial % 8 == 0 ? R::RING_Z_CENTER : z - pick(3) * 30);
        wr_word(&c, player + P::OBJ_XVEL + 16, pick(3) - 1);
        wr_word(&c, player + P::INRING, pick(2));
        wr_word(&c, player + P::WRESTLERNUM, pick(8));
        wr_word(&c, player + P::CLOSEST_XDIST, pick(5) * 50);
        wr_word(&c, player + P::CLOSEST_ZDIST, pick(4) * 30);
        wr_word(&c, player + P::CLOSEST_DIST, pick(4) * 40);
        wr_word(&c, player + P::DRN_MODE, pick(5) - 2);
        wr_word(&c, player + P::DRN_SEEKDIR, pick(16));
        wr_word(&c, player + P::DRN_SEEKDIST, pick(5));
        wr_word(&c, player + P::DRN_BUTCHRG, pick(2));
        wr_word(&c, player + P::DRN_BUTCHRGDLY, pick(3) - 1);
        wr_word(&c, player + P::DRN_JOY, pick(16));
    }
    wr_long(&c, m.symbol("RAND"), seed);
    m.hcount_seed = trial * 29 + 1;
}
}

int check_script_positions()
{
    machine::Machine original, native;
    std::string error;
    if (!original.init("../../xlat", error) || !native.init("../../xlat", error)) return 2;
    const auto rand = original.symbol("RAND"), players = original.symbol("SPRCSTR");
    std::set<uint32_t> returns, reached;
    std::vector<std::pair<std::string, uint32_t>> entries;
    for (const auto &[name, addr] : original.symbols) {
        if (name.compare(0, 7, "DRONE::") != 0) continue;
        if (name.find(".code") != std::string::npos) entries.emplace_back(name, addr);
        if (name.find(".resume") != std::string::npos) returns.insert(addr);
    }
    if (entries.size() != 22 || returns.size() != 36) return 2;
    unsigned cases = 0;
    for (const auto &[name, entry] : entries) for (unsigned trial = 0; trial < 256; ++trial) {
        uint32_t random[2]{};
        for (auto *m : {&original, &native}) {
            gsp_native_clear();
            game_ram_bytes = m->ram.data();
            prepare(*m, trial);
            if (m == &native && !register_drone_ai([&](const char *s) { return m->symbol(s); }, error)) return 2;
            if (!gsp_run_until(&m->cpu, entry, kGspBack)) {
                std::fprintf(stderr, "%s trial %u stopped at %08x\n", name.c_str(), trial, m->cpu.pc);
                return m == &original ? 2 : 1;
            }
            if (m == &native && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
            random[m == &native] = rd_long(&m->cpu, rand);
        }
        const auto next = original.cpu.r[A9];
        // The interpreter reloads its opcode and condition flags at #scplp. A6..A13 and the team state stay live.
        const auto first = original.ram.begin() + (players - machine::kRamBase) / 8;
        if (!std::equal(original.cpu.r + A6, original.cpu.r + A14, native.cpu.r + A6) ||
            !std::equal(original.cpu.r + B0 + 2, original.cpu.r + B0 + 8, native.cpu.r + B0 + 2) ||
            original.cpu.r[SP] != native.cpu.r[SP] || original.hcount_seed != native.hcount_seed || random[0] != random[1] ||
            !std::equal(first, first + 2 * eq::mproc::SPRCSIZ / 8,
                        native.ram.begin() + (players - machine::kRamBase) / 8)) {
            std::fprintf(stderr, "%s trial %u script word %08x/%08x\n", name.c_str(), trial, next, native.cpu.r[A9]);
            return 1;
        }
        if (returns.count(next)) reached.insert(next);
        else if (name != "DRONE::drn_combo.code") return 2; // Combo selects the wrestler-specific script.
        ++cases;
    }
    for (const auto &[name, addr] : original.symbols)
        if (returns.count(addr) && !reached.count(addr)) std::fprintf(stderr, "unreached %s\n", name.c_str());
    std::printf("%u drone script calls, %zu entries, %zu of %zu distinct returns\n",
                cases, entries.size(), reached.size(), returns.size());
    return reached == returns ? 0 : 2;
}

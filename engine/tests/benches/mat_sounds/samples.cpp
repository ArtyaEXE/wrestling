#include "../machine_compare.h"
#include "../match_sound_tables.h"
#include "game/mat_sounds.h"
#include "xlat/eq.h"
#include <array>
#include <set>

namespace {
using namespace wwf;
using namespace game;
}

int check_samples()
{
    std::array<machine::Machine, 3> machines;
    std::string error;
    for (auto &machine : machines) if (!machine.init("../../xlat", error)) return 2;
    for (auto side : {1u, 2u}) if (!sound_bench::erase_match_sound_tables(machines[side])) return 2;
    unsigned cases = 0, written = 0;
    struct Cue { const char *entry; MatSound sound; };
    for (const auto &[entry, sound] : {Cue{"SMALL_BOUNCE", MatSound::bounce}, Cue{"SMALL_RUN", MatSound::run},
                                       Cue{"HIT_THE_MAT", MatSound::heavy_landing}, Cue{"WALK_SOUND", MatSound::walk}}) {
        std::set<uint32_t> sounds;
        for (unsigned seed = 0; seed < 24; ++seed) for (unsigned mode = 0; mode < 8; ++mode) {
            std::array<std::vector<int>, 3> ports;
            for (unsigned side = 0; side < machines.size(); ++side) {
                auto *m = &machines[side];
                if (!m->load_state("ladder.state")) return 2;
                auto &c = m->cpu;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *n) { return m->symbol(n); };
                c.r[SP] -= (mode & 1) * 96;
                c.st_rest &= ~GSP_ST_IE;
                const bool diagnostic = mode & 4;
                c.r[A3] = diagnostic ? 0x211 : 0;
                m->hcount_seed = seed * 0x41c64e6du;
                wr_long(&c, sym("RAND"), (seed + 1) * 0x9e3779b9u);
                wr_word(&c, sym("SOUNDSUP"), mode & 2);
                wr_word(&c, sym("chan1pri"), 0);
                wr_word(&c, sym("chan2pri"), 0);
                m->user = &ports[side];
                m->sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };
                if (side != 0 && !register_mat_sounds(sym, error)) return 2;
                if (side == 2) {
                    c.trace = nullptr; // The loaded fixture has already left the intro.
                    c.running_slice = GSP_DIRECT_TASK;
                    const auto slot = c.r[SP] - 32;
                    constexpr uint32_t marker = 0x1234abcd;
                    wr_long(&c, slot, marker);
                    wr_long(&c, slot - 32, marker);
                    const auto expected = diagnostic ? kGspBack : marker;
                    if (!call_mat_sound(&c, sound) || rd_long(&c, slot) != expected || rd_long(&c, slot - 32) != expected) {
                        std::fprintf(stderr, "%s unexpected return words (seed %u mode %u)\n", entry, seed, mode);
                        return 1;
                    }
                } else {
                    if (!gsp_call(&c, sym(entry))) return side == 0 ? 2 : 1;
                    if (side == 1 && !gsp_native_find(sym(entry))->calls) return 2;
                }
            }
            const auto &original = machines[0];
            for (unsigned side : {1u, 2u}) {
                const auto &candidate = machines[side];
                if (ports[0] != ports[side] || original.cmos != candidate.cmos || !machine_comparison::same(original, candidate)) {
                    std::fprintf(stderr, "%s seed %u mode %u side %u sound writes %zu/%zu flags %08x/%08x\n",
                                 entry, seed, mode, side, ports[0].size(), ports[side].size(),
                                 gsp_get_st(&original.cpu), gsp_get_st(&candidate.cpu));
                    return 1;
                }
            }
            if (mode & 2) sounds.insert(original.cpu.r[A0]);
            written += static_cast<unsigned>(ports[0].size());
            ++cases;
        }
        const std::string routine(entry);
        std::set<uint32_t> expected;
        if (routine == "SMALL_BOUNCE") expected = {0xc0,0xc2,0xd};
        if (routine == "SMALL_RUN") expected = {0xc0,0xc2};
        if (routine == "HIT_THE_MAT") expected = {0x76,0x77,0x78};
        if (routine == "WALK_SOUND") expected = {0x46,0x47};
        if (sounds != expected) {
            std::fprintf(stderr,"%s observed %zu of %zu distinct sounds\n",entry,sounds.size(),expected.size());
            return 2;
        }
    }
    if (!written) return 2;
    std::printf("%u mat sounds matched both entries for RNG, registers, game RAM and %u sound-board writes\n", cases, written);
    return 0;
}

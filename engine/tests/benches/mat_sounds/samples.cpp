#include "../machine_compare.h"
#include "game/mat_sounds.h"
#include "xlat/eq.h"
#include <set>

namespace {
using namespace wwf;
using namespace game;
}

int check_samples()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned cases = 0, written = 0;
    for (const char *entry : {"SMALL_BOUNCE", "SMALL_RUN", "HIT_THE_MAT", "WALK_SOUND"}) {
        std::set<uint32_t> sounds;
        for (unsigned seed = 0; seed < 24; ++seed) for (unsigned mode = 0; mode < 4; ++mode) {
            std::vector<int> ports[2];
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state")) return 2;
                auto &c = m->cpu;
                gsp_native_clear();
                gsp_ram = m->ram.data();
                auto sym = [&](const char *n) { return m->symbol(n); };
                c.r[SP] -= (mode & 1) * 96;
                c.st_rest &= ~GSP_ST_IE;
                c.r[A3] = 0;
                m->hcount_seed = seed * 0x41c64e6du;
                wr_long(&c, sym("RAND"), (seed + 1) * 0x9e3779b9u);
                wr_word(&c, sym("SOUNDSUP"), mode & 2);
                wr_word(&c, sym("chan1pri"), 0);
                wr_word(&c, sym("chan2pri"), 0);
                m->user = &ports[m == &b];
                m->sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };
                if (m == &b && !register_mat_sounds(sym, error)) return 2;
                if (!gsp_call(&c, sym(entry))) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(sym(entry))->calls) return 2;
            }
            if (ports[0] != ports[1] || a.cmos != b.cmos || !machine_comparison::same(a,b)) {
                std::fprintf(stderr,"%s seed %u mode %u sound writes %zu/%zu flags %08x/%08x\n",
                             entry,seed,mode,ports[0].size(),ports[1].size(),gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            if (mode & 2) sounds.insert(a.cpu.r[A0]);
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
    std::printf("%u landing and running sounds matched RNG, registers, game RAM and %u sound-board writes\n",cases,written);
    return 0;
}

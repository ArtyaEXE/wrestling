#include "../machine_compare.h"
#include "../sound_writes.h"

namespace wwf::game { bool register_anim(const SymbolLookup &, std::string &); }

int check_animation()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned cases = 0, writes = 0, wrestler_writes = 0;
    for (uint32_t id : {1u, 0xc0u, 0x8000u, 0x8001u, 0x8002u, 0x8003u, 0x8007u, 0x8012u, 0x801du}) {
        for (unsigned fighter = 0; fighter < 8; ++fighter) for (unsigned elapsed : {0u, 11u, 12u, 13u}) {
            sound_bench::Output outputs[2];
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state")) return 2;
                auto &c = m->cpu; gsp_ram = m->ram.data(); gsp_native_clear();
                auto sym = [&](const char *s) { return m->symbol(s); };
                gsp_set_st(&c, 0x30); c.r[SP] = eq::sys::STCKST;
                c.r[A13] = sym("SPRCSTR"); c.r[A12] = c.r[A13] + eq::mproc::SPRCSIZ - 64;
                wr_word(&c, c.r[A13] + eq::plyr::WRESTLERNUM, fighter);
                wr_word(&c, c.r[A13] + eq::plyr::FOOT_PCNT, 19);
                wr_word(&c, sym("PCNT"), 19 + elapsed);
                const auto script = sym("ram_lst");
                wr_word(&c, script, 0x801a); wr_word(&c, script + 16, id); wr_word(&c, script + 32, 0x8049);
                sound_bench::prepare(*m); outputs[m == &b].attach(*m);
                if (m == &b && !register_anim(sym, error)) return 2;
                c.r[A0] = script;
                if (!call(&c, sym("change_anim1a"))) return m == &b ? 1 : 2;
                if (m == &b && !gsp_native_find(sym("change_anim1a"))->calls) return 2;
            }
            if (outputs[0].writes != outputs[1].writes || !machine_comparison::same(a, b)) {
                std::fprintf(stderr, "animation sound %04x wrestler %u elapsed %u flags %08x/%08x bytes %zu/%zu\n",
                             id, fighter, elapsed, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu),
                             outputs[0].writes.size(), outputs[1].writes.size());
                return 1;
            }
            if (id == 0xc0 && (outputs[0].writes.empty() != (elapsed < 12))) return 2;
            if (id & 0x8000) wrestler_writes += unsigned(outputs[0].writes.size());
            writes += unsigned(outputs[0].writes.size()); ++cases;
        }
    }
    std::printf("%u animation sound commands matched with %u board writes (%u wrestler-specific)\n",
                cases, writes, wrestler_writes);
    return wrestler_writes ? 0 : 2;
}

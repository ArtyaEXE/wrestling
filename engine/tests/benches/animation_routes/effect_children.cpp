#include "../machine_compare.h"
#include "../process_pool.h"
#include <array>
#include <vector>

namespace wwf::game { bool register_anim(const SymbolLookup &, std::string &); }

namespace {
using namespace wwf;
using namespace game;
using Diagnostic = std::array<uint32_t, 3>;
std::vector<Diagnostic> errors;
int diagnostic(gsp_t *c)
{
    errors.push_back({c->r[A1], c->r[A2], c->r[SP]});
    return 0;
}
}

int check_effect_children()
{
    namespace P = eq::plyr;
    namespace M = eq::mproc;
    namespace N = eq::anim;
    machine::Machine original, native;
    std::string error;
    if (!original.init("../../xlat", error) || !native.init("../../xlat", error)) return 2;
    const auto empty_ram = original.ram;
    unsigned cases = 0, spawned = 0, diagnostics = 0;
    enum class Gate { open, disabled, reduced, in_ring, no_partner, one_way, full_pool };
    for (auto opcode : {N::ANI_DEBRIS, N::ANI_DEBRISAT, N::ANI_CREATEPROC, N::ANI_SNOT})
        for (auto gate : {Gate::open, Gate::disabled, Gate::reduced, Gate::in_ring,
                          Gate::no_partner, Gate::one_way, Gate::full_pool})
            for (auto track : {P::ANIMODE, P::ANIMODE2}) {
                std::vector<Diagnostic> expected_errors;
                for (auto *m : {&original, &native}) {
                    auto sym = [&](const char *n) { return m->symbol(n); };
                    m->ram = empty_ram;
                    game_ram_bytes = m->ram.data();
                    gsp_native_clear();
                    auto &c = m->cpu;
                    for (auto &reg : c.r) reg = 0;
                    gsp_set_st(&c, 0x30);
                    c.r[SP] = eq::sys::STCKST;
                    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
                    const auto fighter = sym("SPRCSTR"), partner = fighter + M::SPRCSIZ;
                    const auto script = sym("ram_lst"), slot = fighter + track;
                    wr_long(&c, sym("ACTIVE"), fighter);
                    wr_long(&c, fighter + P::ATTACH_PROC, gate == Gate::no_partner ? 0 : partner);
                    wr_long(&c, partner + P::ATTACH_PROC, gate == Gate::one_way ? 0 : fighter);
                    if (gate == Gate::full_pool) wr_long(&c, sym("FREE"), 0);
                    wr_word(&c, sym("no_debris"), gate == Gate::disabled);
                    wr_word(&c, sym("reduce_bog"), gate == Gate::reduced);
                    wr_word(&c, fighter + P::INRING, gate == Gate::in_ring);
                    wr_word(&c, script, opcode);
                    const bool generic = opcode == N::ANI_CREATEPROC;
                    const bool snot = opcode == N::ANI_SNOT;
                    const auto args = script + (generic ? 64 : snot ? 48 : 16);
                    const auto next = args + (generic ? 3 : snot ? 4 : 5) * 16;
                    const auto wake = sym(generic ? "CREATE_SWEAT" : snot ? "SUCIDE" : "react_debris");
                    if (generic || snot) wr_long(&c, script + 16, wake);
                    if (generic) wr_word(&c, script + 48, 0x45);
                    wr_word(&c, next, N::ANI_END);
                    c.r[A13] = fighter;
                    c.r[A10] = slot;
                    c.r[A9] = 0x13579bdf;
                    c.r[A4] = script;
                    if ((m == &native && !register_anim(sym,error)) ||
                        !gsp_native_register(sym("ERRORLOG"), 1, diagnostic, "effect allocation diagnostic")) return 2;
                    errors.clear();
                    if (!call(&c, sym("_next_command1"))) return 2;
                    const bool allowed = generic || snot || (gate != Gate::disabled && gate != Gate::reduced && gate != Gate::in_ring &&
                        (opcode != N::ANI_DEBRISAT || (gate != Gate::no_partner && gate != Gate::one_way)));
                    const bool full = gate == Gate::full_pool;
                    const auto child = rd_long(&c, fighter);
                    if (bool(child) != (allowed && !full) || errors.size() != unsigned(full) ||
                        (full && errors.front()[1] != 4) || rd_long(&c, slot + 0x30) != next) {
                        std::fprintf(stderr, "%s command %x gate %u child %x expected %u errors %zu pc %x/%x\n",
                                     m == &original ? "original" : "native", opcode, unsigned(gate), child,
                                     unsigned(allowed && !full), errors.size(), rd_long(&c, slot + 0x30), next);
                        return 1;
                    }
                    if (child && (rd_long(&c, child + M::PWAKE) != wake || rd_long(&c, child + M::PA8) != args ||
                        rd_long(&c, child + M::PA9) != 0x13579bdf || rd_long(&c, child + M::PA10) != slot ||
                        rd_long(&c, child + M::PA11) != (opcode == N::ANI_DEBRISAT ? partner : fighter) ||
                        rd_word(&c, child + M::PROCID) != (generic ? 0x45u : 0u))) {
                        std::fprintf(stderr, "wrong inherited context for command %x gate %u track %x\n", opcode, unsigned(gate), track);
                        return 1;
                    }
                    if (m == &original) {
                        expected_errors = errors;
                        spawned += bool(child);
                        diagnostics += unsigned(errors.size());
                    }
                }
                if (expected_errors != errors || !machine_comparison::same(original, native)) {
                    std::fprintf(stderr, "effect command %x gate %u track %x differs\n", opcode, unsigned(gate), track);
                    return 1;
                }
                ++cases;
            }
    std::printf("%u animation effect commands matched, %u children and %u pool exhaustion diagnostics\n",
                cases, spawned, diagnostics);
    return 0;
}

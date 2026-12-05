#include "../machine_compare.h"
#include "../process_pool.h"
#include <array>

namespace {
using namespace wwf;
using namespace wwf::game;
namespace P = eq::plyr;
namespace M = eq::mproc;

constexpr const char *targets[] = {"create_impact", "create_impact2", "create_impact3", "create_impact4",
    "create_impact5", "create_impact_salt", "create_impact_flykick", "create_bucket_salt", "BROKEN_ARM_BLOOD", "DO_EYES"};
constexpr uint32_t marker = 0x81234567;
enum class Mode { regular, special, disabled, reduced, one_slot, exhausted };
using Diagnostic = std::array<uint32_t, 3>;
std::vector<Diagnostic> errors;

int log_error(gsp_t *c)
{
    errors.push_back({c->r[A1], c->r[A2], c->r[SP]});
    return returns(c);
}

bool run(machine::Machine &m, const char *target, bool native, unsigned side, Mode mode)
{
    namespace A = eq::anim;
    if (!m.load_state("ladder.state")) return false;
    auto sym = [&](const char *name) { return m.symbol(name); };
    gsp_native_clear();
    game_ram_bytes = m.ram.data();
    std::string error;
    if (native && !wwf::native::register_all(sym, error)) {
        std::fprintf(stderr, "Particle fixture registration: %s\n", error.c_str());
        return false;
    }
    if (!gsp_native_register(sym("ERRORLOG"), 1, log_error, "particle allocation diagnostic")) return false;
    errors.clear();

    auto &c = m.cpu;
    gsp_set_st(&c, 0x30);
    c.trace = nullptr;
    c.traps = c.frame_dispatches = c.sync_dispatches = c.sync_calls = 0;
    const auto fighter = sym("SPRCSTR") + side * M::SPRCSIZ;
    const auto partner = sym("SPRCSTR") + (1 - side) * M::SPRCSIZ;
    const auto track = fighter + (side ? P::ANIMODE2 : P::ANIMODE);
    const auto script = c.r[SP] - 0x2000;
    const auto saved_track = c.r[SP] - 64;
    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
    wr_long(&c, sym("ACTIVE"), fighter);
    wr_long(&c, fighter, 0);
    if (mode == Mode::special) {
        const auto first = sym("SPRCSTR") + 2 * M::SPRCSIZ;
        wr_long(&c, sym("FREE"), first);
        for (unsigned i = 0; i < M::SNPROC - 2; ++i)
            wr_long(&c, first + i * M::SPRCSIZ, i + 1 == M::SNPROC - 2 ? sym("PRCSTR") : first + (i + 1) * M::SPRCSIZ);
    } else if (mode == Mode::one_slot) {
        wr_long(&c, sym("PRCSTR"), 0);
    } else if (mode == Mode::exhausted) {
        wr_long(&c, sym("FREE"), 0);
    }
    wr_long(&c, fighter + P::WHOIHIT, partner);
    wr_word(&c, partner + P::WRESTLERNUM, 2 + side);
    wr_word(&c, sym("no_debris"), mode == Mode::disabled);
    wr_word(&c, sym("reduce_bog"), mode == Mode::reduced);
    wr_long(&c, sym("RAND"), 0x8bf351d9u * (1 + side + unsigned(mode)));
    wr_long(&c, saved_track, marker);

    c.r[A4] = script;
    c.r[A9] = 0x13579bdf;
    c.r[A10] = track;
    c.r[A13] = fighter;
    const auto destination = sym(target), decoder = sym("_next_command1");
    if (!destination || !decoder) return false;
    wr_word(&c, script, A::ANI_CODE);
    wr_long(&c, script + 16, destination);
    wr_word(&c, script + 48, A::ANI_END);

    if (!native) return call(&c, decoder);
    const auto *entry = gsp_native_find(decoder);
    if (!entry) return false;
    c.running_slice = GSP_DIRECT_TASK;
    gsp_push(&c, kGspBack);
    c.pc = decoder;
    entry->fn(&c);
    if (mode != Mode::exhausted && mode != Mode::one_slot &&
        (rd_long(&c, saved_track) != marker || c.traps || c.frame_dispatches || c.sync_dispatches || c.sync_calls)) {
        std::fprintf(stderr, "Animation particles used the CPU stack or dispatch: %s\n", target);
        return false;
    }
    return !c.stop && c.pc == kGspBack;
}
}

int check_particle_family()
{
    machine::Machine reference, candidate;
    std::string error;
    if (!reference.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    unsigned cases = 0, diagnostics = 0;
    for (const auto *target : targets) for (unsigned side : {0u, 1u}) {
        for (const auto mode : {Mode::regular, Mode::special, Mode::disabled, Mode::reduced, Mode::one_slot, Mode::exhausted}) {
            if (!run(reference, target, false, side, mode)) return 2;
            const auto expected = errors;
            if (!run(candidate, target, true, side, mode) || errors != expected ||
                !machine_comparison::same(reference, candidate)) {
                std::fprintf(stderr, "Animation particle differs: %s side %u mode %u, diagnostics %zu/%zu\n",
                    target, side, unsigned(mode), expected.size(), errors.size());
                return 1;
            }
            ++cases;
            diagnostics += static_cast<unsigned>(expected.size());
        }
    }
    std::printf("%u cases across %zu animation particles matched, including %u allocation diagnostics\n",
                cases, std::size(targets), diagnostics);
    return diagnostics ? 0 : 1;
}

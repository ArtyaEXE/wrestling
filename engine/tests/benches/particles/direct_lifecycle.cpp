#include "effect_bench.h"

namespace {
using namespace particle_bench;
namespace P = eq::special;
namespace W = eq::plyr;
namespace M = eq::mproc;
using namespace impact_fields;

enum class Effect { impact, following_impact, arm_spray, blood_drop, salt_bucket };
struct Scenario { Effect effect; const char *start; };
constexpr Scenario scenarios[] = {{Effect::impact, "impact_proc2"}, {Effect::following_impact, "impact_proc"},
    {Effect::arm_spray, "DO_BLOOD_1"}, {Effect::blood_drop, "GLOB_BLOOD"},
    {Effect::salt_bucket, "__blk318#salt_from_bucket"}};

uint32_t particle_slot(const machine::Machine &m) { return m.symbol("SPRCSTR") + 2 * M::SPRCSIZ; }

bool prepare(machine::Machine &m, Effect effect, unsigned seed)
{
    if (!m.load_state("ladder.state")) return false;
    game_ram_bytes = m.ram.data();
    auto &c = m.cpu;
    gsp_set_st(&c, 0x30);
    c.trace = nullptr;
    c.traps = c.frame_dispatches = c.sync_dispatches = c.sync_calls = 0;
    const auto p = particle_slot(m), owner = m.symbol("SPRCSTR") + (seed & 1) * M::SPRCSIZ;
    c.r[A13] = p;
    c.r[A12] = p + M::SPRCSIZ;
    c.r[A10] = c.r[A11] = owner;
    c.r[A9] = (seed & 2) ? eq::display::M_FLIPH : 0;
    wr_word(&c, owner + W::WRESTLERNUM, seed);
    wr_word(&c, owner + W::OBJ_CONTROL, ((seed & 2) ? eq::display::M_FLIPH : 0) | ((seed & 4) ? 0x8000 : 0));
    wr_long(&c, owner + W::OBJ_XPOS, 0x1235678);
    wr_long(&c, owner + W::OBJ_YPOS, 0x863412);
    wr_long(&c, owner + W::OBJ_ZPOS, 0x41280fa);
    wr_long(&c, owner + W::OBJ_XVEL, 0xfffe8000);
    wr_word(&c, owner + W::GROUND_Y, (seed & 2) ? 48 : 0xfff0);
    wr_word(&c, owner + W::DEBRIS_X, 9);
    wr_word(&c, owner + W::DEBRIS_Y, 2);
    wr_word(&c, m.symbol("ROLLING_COUNT"), seed & 1);
    wr_long(&c, m.symbol("RAND"), 0x32d7f55du * (1 + seed));
    if (effect == Effect::impact || effect == Effect::following_impact) {
        wr_long(&c, p + kAnim, rd_long(&c, m.symbol("__blk318#exp_tbl") + seed * 32));
        wr_long(&c, p + kX, 0x1541234);
        wr_long(&c, p + kY, 0xff9800fd);
        wr_word(&c, p + kZ, 0x400);
        wr_word(&c, p + kFlags, eq::sys::DMAWNZ);
        wr_long(&c, p + kPalette, m.symbol("SALTTR_P"));
    }
    return true;
}

struct Sleep { uint32_t ticks{}, wake{}; };

std::optional<Sleep> step(machine::Machine &m, bool direct, uint32_t entry)
{
    if (!hooks(m, direct)) return std::nullopt;
    auto &c = m.cpu;
    if (!direct) {
        if (!gsp_run_until(&c, entry, kGspBack)) return std::nullopt;
        return slept ? Sleep{c.r[A0], gsp_pop(&c)} : Sleep{};
    }
    std::string error;
    if (!register_particle_sweat([&](const char *name) { return m.symbol(name); }, error)) return std::nullopt;
    const auto *handler = gsp_native_find_entry(entry);
    if (!handler) return std::nullopt;
    c.running_slice = GSP_DIRECT_TASK;
    c.pc = entry;
    handler->fn(&c);
    if (c.stop || c.traps || c.frame_dispatches || c.sync_dispatches || c.sync_calls) return std::nullopt;
    if (c.pc == m.symbol("PRCSLP")) return Sleep{c.r[A0], gsp_pop(&c)};
    if (c.pc == m.symbol("SUCIDE")) return Sleep{};
    return std::nullopt;
}

bool same_effect(machine::Machine &a, machine::Machine &b, bool impact, uint32_t old_word)
{
    const auto return_slot = particle_slot(a) + M::SPRCSIZ - 32;
    if (impact && (gsp_read(&b.cpu, return_slot, 32) != old_word || b.cpu.r[A12] != return_slot + 32)) return false;
    // The original records JSRP's return in inactive process stack storage.
    if (impact) gsp_write(&b.cpu, return_slot, 32, gsp_read(&a.cpu, return_slot, 32));
    const bool matched = same(a, b, 256, ~(1u << SP), 0);
    if (impact) gsp_write(&b.cpu, return_slot, 32, old_word);
    return matched;
}

bool seed_match(machine::Machine &m)
{
    std::string extra, error;
    if (!m.load_state("ladder.state", &extra)) return false;
    game_ram_bytes = m.ram.data();
    const SymbolLookup lookup = [&](const char *name) { return m.symbol(name); };
    bind_process_lists({lookup, error});
    if (!error.empty()) return false;
    auto *c = &m.cpu;
    const auto owner = m.symbol("SPRCSTR");
    const ProcessLocals locals{0, eq::display::M_FLIPH, owner, owner};
    const auto spawn = [&](const char *name) { return spawn_process(c, owner, eq::game::DEBRIS_PID, m.symbol(name), locals); };
    for (const char *effect : {"DO_BLOOD_1", "GLOB_BLOOD", "__blk318#salt_from_bucket"}) {
        if (!spawn(effect)) return false;
    }
    const auto impact = spawn("impact_proc");
    if (!impact) return false;
    wr_long(c, *impact + kAnim, rd_long(c, m.symbol("__blk318#exp_tbl")));
    wr_long(c, *impact + kX, rd_long(c, owner + W::OBJ_XPOS));
    wr_long(c, *impact + kY, rd_long(c, owner + W::OBJ_YPOS));
    wr_word(c, *impact + kZ, 0x400);
    wr_word(c, *impact + kFlags, eq::sys::DMAWNZ);
    wr_long(c, *impact + kPalette, m.symbol("SALTTR_P"));
    wr_word(c, owner + W::DEBRIS_X, 9);
    return m.save_state("particle_tasks.state", extra);
}
}

int check_direct_lifecycle()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned ticks = 0, snapshots = 0;
    for (const auto &scenario : scenarios) for (unsigned seed = 0; seed < 8; ++seed) {
        if (!prepare(a, scenario.effect, seed) || !prepare(b, scenario.effect, seed)) return 2;
        const bool impact = scenario.effect == Effect::impact || scenario.effect == Effect::following_impact;
        auto entry = a.symbol(scenario.start);
        for (unsigned tick = 0; ; ++tick) {
            if (scenario.effect == Effect::salt_bucket && tick == 4) for (auto *m : {&a, &b})
                gsp_write(&m->cpu, m->cpu.r[A10] + W::DEBRIS_X, 16, 0);
            const auto old_word = gsp_read(&b.cpu, particle_slot(b) + M::SPRCSIZ - 32, 32);
            const auto original = step(a, false, entry), candidate = step(b, true, entry);
            if (!original || !candidate || original->wake != candidate->wake || original->ticks != candidate->ticks ||
                !same_effect(a, b, impact, old_word)) {
                std::fprintf(stderr, "Direct particle %s seed %u wake %u differs at %08x\n",
                             scenario.start, seed, tick, entry);
                return 1;
            }
            ++ticks;
            if (!original->wake) break;
            if (tick == 2) {
                auto &source = (seed & 1) ? a : b;
                const char *path = (seed & 1) ? "particle_original_wake.state" : "particle_cpp_wake.state";
                if (!source.save_state(path) || !b.load_state(path)) return 2;
                ++snapshots;
            }
            if (tick >= 150) return 2;
            entry = original->wake;
        }
    }
    std::printf("%u direct particle wakes matched in five lifecycles, with %u snapshot resumes\n", ticks, snapshots);
    return snapshots == std::size(scenarios) * 8 && seed_match(b) ? 0 : 1;
}

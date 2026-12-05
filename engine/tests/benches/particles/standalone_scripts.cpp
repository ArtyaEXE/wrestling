#include "game/animation_legacy.h"
#include "game/particles.h"
#include "machine/machine.h"
#include "xlat/particle_animation.inc"
#include <algorithm>
#include <array>
#include <cstdio>

int compare_erased_particle_scripts(wwf::machine::Machine &reference, wwf::machine::Machine &candidate);

namespace {
using namespace wwf;
using namespace wwf::game;
namespace P = eq::special;
namespace D = eq::display;
using namespace animation_abi;

bool no_cpu(const gsp_t &c)
{
    return !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls && !c.traps;
}

bool erase_commands(machine::Machine &m)
{
    const auto table = m.symbol("__blk574#ani_commands"), end = m.symbol("_asp_zip");
    constexpr size_t bytes = std::size(particle_commands) * sizeof(uint32_t);
    if (table < machine::kRomBase || end - table != bytes * 8) return false;
    const auto first = (table - machine::kRomBase) / 8;
    if (first + bytes > m.rom.size()) return false;
    std::array<uint32_t, std::size(particle_commands)> original;
    for (unsigned i = 0; i < original.size(); ++i) original[i] = rd_long(&m.cpu, table + i * 32);
    std::fill_n(m.rom.begin() + first, bytes, 0);
    m.symbols.erase("__blk574#ani_commands");
    for (const auto &callback : particle_callbacks) m.symbols.erase(std::string(callback.label));
    m.symbols.erase("batU_anim");
    m.symbols.erase("boneL_anim");
    for (unsigned i = 0; i < original.size(); ++i) {
        m.cpu.c = 1;
        if (particle_command_address(&m.cpu, i) != original[i] || m.cpu.c) {
            std::fprintf(stderr, "Particle opcode %u differs after erasing the ROM table\n", i);
            return false;
        }
    }
    return true;
}

bool prepare(machine::Machine &m)
{
    if (!m.load_state("ladder.state")) return false;
    gsp_native_clear();
    game_ram_bytes = m.ram.data();
    auto &c = m.cpu;
    c.trace = nullptr;
    gsp_set_st(&c, 0x30);
    std::string error;
    if (register_particle_animation([&](const char *name) { return m.symbol(name); }, error)) return true;
    std::fprintf(stderr, "%s\n", error.c_str());
    return false;
}

bool rejects(machine::Machine &m, uint32_t opcode, uint32_t expected_pc, std::string_view reason)
{
    if (!prepare(m)) return false;
    auto *c = &m.cpu;
    const auto particle = m.symbol("PRCSTR"), sprite = m.symbol("OBJSTR"), script = m.symbol("ram_lst");
    const auto sp = c->r[SP];
    c->fault = nullptr;
    c->stop = 0;
    wr_long(c, particle + P::SP_OBJ, sprite);
    wr_long(c, particle + P::SP_ANIPC, script);
    wr_word(c, particle + P::SP_DIE, 0);
    wr_word(c, particle + P::SP_ANICNT, 1);
    wr_word(c, script, opcode);
    wr_long(c, script + 16, expected_pc);
    return !advance_particle_frames(c, particle) && c->stop && c->fault && c->fault == reason &&
           c->fault_pc == expected_pc && c->r[SP] == sp && no_cpu(*c) &&
           rd_long(c, particle + P::SP_ANIPC) == script + (opcode == P::ASP_CODE ? 48 : 0);
}

using Frame = std::array<uint32_t, 4>;
std::optional<Frame> run_across_wait(machine::Machine &m, bool reload)
{
    if (!prepare(m)) return std::nullopt;
    auto *c = &m.cpu;
    const auto particle = m.symbol("PRCSTR"), sprite = m.symbol("OBJSTR"), script = m.symbol("ram_lst");
    const auto image = m.symbol("FNT9_5"), seed = m.symbol("RAND");
    // The explicit entry must use the supplied particle and its sprite.
    c->r[A13] = particle + eq::mproc::PRCSIZ;
    c->r[A8] = 0;
    const auto tick = [&]() {
        if (reload) return advance_particle_frames(c, particle);
        const auto address = m.symbol("sp_animate");
        const auto *entry = gsp_native_find(address);
        if (!entry) return false;
        c->r[A13] = particle;
        c->r[A8] = sprite;
        c->pc = address;
        gsp_push(c, kGspBack);
        entry->fn(c);
        c->r[A13] = particle + eq::mproc::PRCSIZ;
        return c->pc == kGspBack && !c->stop;
    };
    const auto stack = c->r[SP];
    constexpr uint32_t marker = 0xf975a1ce;
    wr_long(c, stack - 32, marker);
    wr_long(c, particle + P::SP_OBJ, sprite);
    wr_long(c, particle + P::SP_ANIPC, script);
    wr_long(c, particle + P::SP_OBJ_YVEL, 1);
    wr_word(c, particle + P::SP_DIE, 0);
    wr_word(c, particle + P::SP_ANICNT, 1);
    wr_long(c, sprite + D::OIMG, image);
    wr_long(c, seed, 0x70708080);
    wr_word(c, script, P::ASP_WAITNEGYVEL);
    wr_word(c, script + 16, P::ASP_CODE);
    wr_long(c, script + 32, particle_callback_address("__blk703#set_yvel"));
    wr_word(c, script + 64, 5);
    wr_long(c, script + 80, image);
    if (!tick() || rd_long(c, particle + P::SP_ANIPC) != script ||
        rd_word(c, particle + P::SP_ANICNT) != 1) return std::nullopt;
    if (reload && (!m.save_state("particle_command_wait.state") || !m.load_state("particle_command_wait.state")))
        return std::nullopt;
    game_ram_bytes = m.ram.data();
    wr_long(c, particle + P::SP_OBJ_YVEL, 0);
    if (!tick() || c->r[SP] != stack || (reload && rd_long(c, stack - 32) != marker) ||
        c->r[A13] != particle + eq::mproc::PRCSIZ || !no_cpu(*c)) return std::nullopt;
    return Frame{rd_long(c, particle + P::SP_ANIPC), rd_word(c, particle + P::SP_ANICNT),
                 rd_long(c, particle + P::SP_OBJ_YVEL), rd_long(c, seed)};
}
} // namespace

int check_standalone_particle_animation()
{
    machine::Machine reference, candidate;
    std::string error;
    if (gsp_nmodules || !reference.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    const auto unknown_callback = candidate.symbol("_asp_zip");
    if (!erase_commands(candidate)) return 1;
    if (!rejects(candidate, 0x8083, candidate.symbol("ram_lst"), "unknown SPECIAL particle animation command") ||
        !rejects(candidate, P::ASP_CODE, unknown_callback, "unknown ASP_CODE callback")) {
        std::fputs("The standalone particle decoder did not stop safely on an invalid command or callback\n", stderr);
        return 1;
    }
    // Counters and faults from one case must not carry into the next script comparison.
    candidate.cpu.stop = 0;
    candidate.cpu.fault = nullptr;
    const auto expected = run_across_wait(reference, false), resumed = run_across_wait(candidate, true);
    if (!expected || !resumed || *expected != *resumed || (*resumed)[0] != candidate.symbol("ram_lst") + 112 ||
        (*resumed)[1] != 5 || (*resumed)[2] == 0) {
        std::fputs("The standalone particle decoder did not resume the saved wait and callback\n", stderr);
        return 1;
    }
    std::printf("%zu particle commands checked with ROM erased, including a saved wait before ASP_CODE\n",
                std::size(particle_commands));
    return compare_erased_particle_scripts(reference, candidate);
}

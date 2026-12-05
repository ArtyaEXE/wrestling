#include "game/particles.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include "xlat/particle_animation.inc"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::special;
namespace D = eq::display;

struct Row {
    const char *script;
    uint32_t opcode;
    int32_t x, y, vy;
    unsigned control;
    bool change;
};
struct Result {
    std::vector<uint8_t> ram;
    std::vector<uint16_t> palette;
    std::vector<uint8_t> process_history;
    // Registers, status, next script address, duration, image and RNG after each of four ticks.
    std::vector<std::array<uint32_t, 39>> steps;
};

bool run(machine::Machine &m, const Row &row, bool cpp, bool direct, Result &out)
{
    if (!m.load_state("ladder.state")) return false;
    game_ram_bytes = m.ram.data();
    auto sym = [&](const char *name) { return m.symbol(name); };
    gsp_native_clear();
    std::string error;
    if (cpp && !register_particle_animation(sym, error)) return false;
    auto &c = m.cpu;
    c.st_rest &= ~GSP_ST_IE;
    const auto proc = sym("PRCSTR"), obj = sym("OBJSTR"), base = proc + 4 * eq::mproc::PRCSIZ;
    const auto frame = base + 256, other = base + 512, sp = c.r[SP];
    if (!proc || !obj) return false;
    const auto image = sym("FNT9_5");
    auto put_frame = [&](uint32_t dst, uint32_t delay, uint32_t img) {
        wr_word(&c, dst, delay);
        wr_long(&c, dst + 16, img);
        wr_word(&c, dst + 48, P::ASP_DIE);
    };
    put_frame(frame, 2, image);
    put_frame(other, 1, sym("SALT01"));
    wr_word(&c, base, row.opcode);
    uint32_t after = base + 16;
    switch (row.opcode) {
    case P::ASP_COLLBOX:
        for (unsigned i = 0; i < 6; ++i) { wr_word(&c, after, 15 * i - 32); after += 16; }
        break;
    case P::ASP_SETWORD:
    case P::ASP_SETLONG:
        wr_word(&c, after, P::SP_LIFESPAN);
        wr_long(&c, after + 16, 0x735afede);
        after += row.opcode == P::ASP_SETWORD ? 32 : 48;
        break;
    case P::ASP_ADD_YVEL:
    case P::ASP_SET_GRAV:
        wr_long(&c, after, 0xffff8081);
        after += 32;
        break;
    case P::ASP_CODE:
        wr_long(&c, after, direct ? animation_abi::particle_callback_address("__blk787#set_xv") : sym("DUMRETS"));
        after += 32;
        break;
    case P::ASP_GOTO:
        wr_long(&c, after, other);
        after += 32;
        break;
    }
    // Give synthetic frames different compression bits from both the sprite and the source font.
    const auto header = base + 768;
    for (unsigned off = 0; off < 160; off += 32) wr_long(&c, header + off, rd_long(&c, image + off));
    wr_word(&c, header + eq::sys::ICTRL, 0x6b80);
    wr_word(&c, obj + D::OCTRL, 0xa647);
    put_frame(after, 2, header);
    auto start = row.script ? sym(row.script) : base;
    if (!start && direct && std::string_view(row.script) == "batU_anim") start = animation_abi::batU_anim;
    if (!start) {
        std::fprintf(stderr, "Missing particle fixture script %s\n", row.script);
        return false;
    }
    c.r[A13] = proc;
    c.r[A8] = obj;
    c.r[A0] = start;
    wr_long(&c, proc + P::SP_OBJ, obj);
    wr_long(&c, proc + P::SP_ANIBASE, frame);
    wr_long(&c, proc + P::SP_ANIPC, start);
    wr_word(&c, proc + P::SP_ANICNT, 1);
    wr_word(&c, proc + P::SP_DIE, 0);
    wr_word(&c, proc + P::SP_OBJCONTROL, row.control);
    wr_long(&c, proc + P::SP_OBJ_XVEL, row.x);
    wr_long(&c, proc + P::SP_OBJ_YPOS, row.y);
    wr_long(&c, proc + P::SP_OBJ_YVEL, row.vy);
    wr_long(&c, proc + P::SP_OBJ_ZVEL, 0xffff1234);
    wr_long(&c, proc + P::SP_GROUND_Y, 0x0002ffff);
    wr_long(&c, obj + D::OIMG, row.control ? sym("SALT01") : image);
    const auto animate = sym("sp_animate"), change = sym("sp_change_anim");
    unsigned frames = row.script ? 45 : 4;
    for (unsigned i = 0; i < frames; ++i) {
        if (i == 3 && row.script) {
            wr_long(&c, proc + P::SP_OBJ_YVEL, 0xfffc0000);
            wr_long(&c, proc + P::SP_OBJ_YPOS, 0);
        }
        const auto entry = i == 0 && row.change ? change : animate;
        bool ok;
        if (direct) {
            const auto *handler = gsp_native_find(entry);
            if (!handler) return false;
            c.pc = entry;
            gsp_push(&c, kGspBack);
            handler->fn(&c);
            ok = c.pc == kGspBack && !c.stop && !c.traps && !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls;
        } else {
            ok = call(&c, entry);
        }
        if (!ok) {
            std::fprintf(stderr, "particle script fault at %08x: %s\n", c.fault_pc, c.fault ? c.fault : "unknown");
            return false;
        }
        if (cpp && !direct && !gsp_native_find(entry)->calls) return false;
        std::array<uint32_t, 39> state{};
        std::copy_n(c.r, 32, state.begin());
        state[32] = gsp_get_st(&c);
        state[33] = rd_long(&c, proc + P::SP_ANIPC);
        state[34] = rd_word(&c, proc + P::SP_ANICNT);
        state[35] = rd_long(&c, obj + D::OIMG);
        state[36] = m.hcount_seed;
        state[37] = rd_long(&c, obj + D::OCTRL);
        state[38] = rd_long(&c, obj + D::OPAL);
        out.steps.push_back(state);
        auto fields = m.ram.begin() + (proc + eq::mproc::PDATA - machine::kRamBase) / 8;
        out.process_history.insert(out.process_history.end(), fields, fields + (eq::mproc::PRCSIZ - eq::mproc::PDATA) / 8);
    }
    out.ram = m.ram;
    auto stack = out.ram.begin() + (sp - machine::kRamBase) / 8;
    std::fill(stack - 256, stack, 0);
    out.palette = m.colram;
    return true;
}
int compare_particle_scripts(machine::Machine &reference, machine::Machine &candidate, bool standalone)
{
    std::vector<Row> rows;
    for (auto opcode = P::ASP_ZIP; opcode <= P::ASP_SET_GRAV; ++opcode) {
        for (int speed : {-1, 0, 1}) {
            rows.push_back({nullptr, opcode, 0, speed > 0 ? 0x10000 : 0x30000, speed, 1, false});
            rows.push_back({nullptr, opcode, 0, 0x20000, speed, 0, false});
        }
    }
    rows.push_back({nullptr, 0xff02, 0, 0, 0, 0, false}); // the dispatcher takes the low command byte
    for (const auto *script : {"bat_anim", "batLR_anim", "batU_anim", "bone2_anim", "salt_grow", "reaper_grow", "saltsplat_anim"})
        for (int vx : {-0xc001, -0xc000, 0, 0xc000, 0xc001})
            rows.push_back({script, 0, vx, 0, 0x1000, vx < 0 ? D::M_FLIPH : 0u, true});
    for (const auto &row : rows) {
        Result a, b;
        if (!run(reference, row, standalone, standalone, a)) return 2;
        if (!run(candidate, row, true, standalone, b)) return candidate.cpu.fault ? 1 : 2;
        if (a.steps == b.steps && a.process_history == b.process_history && a.ram == b.ram && a.palette == b.palette) continue;
        std::fprintf(stderr, "particle script %s opcode %x vx %d y %d vy %d\n", row.script ? row.script : "RAM",
                     row.opcode, row.x, row.y, row.vy);
        for (size_t i = 0; i < a.steps.size(); ++i) {
            if (a.steps[i] == b.steps[i]) continue;
            for (size_t j = 0; j < a.steps[i].size(); ++j) if (a.steps[i][j] != b.steps[i][j])
                std::fprintf(stderr, "tick %zu field %zu %08x/%08x\n", i, j, a.steps[i][j], b.steps[i][j]);
            break;
        }
        if (a.ram != b.ram) {
            auto diff = std::mismatch(a.ram.begin(), a.ram.end(), b.ram.begin());
            std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8*(diff.first-a.ram.begin())), *diff.first, *diff.second);
        }
        return 1;
    }
    std::printf("%zu particle script cases match%s\n", rows.size(),
                standalone ? " without original modules or a ROM command table" : " the original");
    return 0;
}
} // namespace

int check_particle_scripts()
{
    machine::Machine reference, candidate;
    std::string error;
    if (!reference.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    return compare_particle_scripts(reference, candidate, false);
}

int compare_erased_particle_scripts(machine::Machine &reference, machine::Machine &candidate)
{
    return compare_particle_scripts(reference, candidate, true);
}

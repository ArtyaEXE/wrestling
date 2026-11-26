#include "game/particles.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::special;
namespace W = eq::plyr;
namespace D = eq::display;

bool slept;
int stop_at_sleep(gsp_t *c) { slept = true; c->pc = kGspBack; return 1; }
int stop_at_end(gsp_t *c) { slept = false; c->pc = kGspBack; return 1; }

bool same(const machine::Machine &a, const machine::Machine &b)
{
    const auto &c = a.cpu;
    const auto top = (c.r[SP] - machine::kRamBase) / 8;
    auto range = [&](size_t first, size_t end) {
        const auto it = std::mismatch(a.ram.begin() + first, a.ram.begin() + end, b.ram.begin() + first);
        if (it.first == a.ram.begin() + end) return true;
        std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8*(it.first-a.ram.begin())), *it.first, *it.second);
        return false;
    };
    for (unsigned i = 0; i < 32; ++i) if (c.r[i] != b.cpu.r[i]) {
        std::fprintf(stderr, "register %u %08x/%08x\n", i, c.r[i], b.cpu.r[i]);
        return false;
    }
    return gsp_get_st(&c) == gsp_get_st(&b.cpu) && a.colram == b.colram && a.hcount_seed == b.hcount_seed &&
           range(0, top - 256) && range(top, a.ram.size());
}

bool prepare(machine::Machine &m, int side, bool flip)
{
    if (!m.load_state("ladder.state")) return false;
    auto &c = m.cpu;
    gsp_ram = m.ram.data();
    const auto proc = m.symbol("PRCSTR"), owner = m.symbol("SPRCSTR");
    c.r[A13] = proc;
    c.r[A11] = owner;
    c.r[A12] = proc + eq::mproc::PRCSIZ;
    c.st_rest &= ~GSP_ST_IE;
    wr_word(&c, owner + W::PLYR_SIDE, side);
    wr_word(&c, owner + W::OBJ_CONTROL, flip ? D::M_FLIPH : 0);
    wr_long(&c, owner + W::OBJ_XPOS, rd_long(&c, m.symbol("WORLDTLX")) + (200u << 16));
    wr_long(&c, owner + W::OBJ_YPOS, 0x40000);
    wr_long(&c, owner + W::OBJ_ZPOS, 0x4350000);
    wr_word(&c, owner + W::GROUND_Y, 0);
    wr_word(&c, owner + W::INRING, 1);
    for (const auto *name : {"neutral_objlist", "plyr1_objlist", "plyr2_objlist"})
        wr_long(&c, m.symbol(name), 0);
    return true;
}

bool hooks(machine::Machine &m, bool cpp)
{
    gsp_native_clear();
    gsp_ram = m.ram.data();
    auto sym = [&](const char *name) { return m.symbol(name); };
    std::string error;
    if (cpp && (!register_particle_effects(sym, error) || !register_particle_motion(sym, error) ||
                !register_particle_animation(sym, error))) return false;
    return gsp_native_register(sym("PRCSLP"), 1, stop_at_sleep, "bench sleep") &&
           gsp_native_register(sym("SUCIDE"), 1, stop_at_end, "bench end");
}
} // namespace

int check_salt()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (int side : {-1, 0, 1}) for (bool flip : {false, true})
        for (int boundary : {-256, -255, 255, 256, 0}) {
            if (!prepare(a, side, flip) || !prepare(b, side, flip)) return 2;
            auto entry = a.symbol("yok_salt_spray");
            const auto wake = a.symbol("SPECIAL::__blk546.inring.wake");
            for (unsigned frame = 0; frame < 150; ++frame) {
                uint32_t next[] = {0, 0};
                for (auto *m : {&a, &b}) {
                    if (!hooks(*m, m == &b)) return 2;
                    auto &c = m->cpu;
                    const auto proc = c.r[A13], other = proc + eq::mproc::PRCSIZ;
                    if (frame == 1) {
                        // Insert another projectile in front of the active one before unlinking it.
                        auto list = m->symbol(side < 0 ? "neutral_objlist" : side ? "plyr2_objlist" : "plyr1_objlist");
                        wr_long(&c, other + P::SP_NEXT, rd_long(&c, list));
                        wr_long(&c, list, other);
                        if (boundary) {
                            const auto center = rd_word(&c, m->symbol("WORLDTLX") + 16) + 200;
                            wr_word(&c, proc + P::SP_OBJ_XPOSINT, center + boundary);
                        }
                    }
                    if (boundary == 0 && frame == 4) wr_word(&c, proc + P::SP_DIE, 2);
                    if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                    next[m == &b] = slept ? gsp_pop(&c) : 0u;
                    if (m == &b && !gsp_native_find(entry)->calls) return 2;
                }
                if (next[0] != next[1] || !same(a, b)) {
                    std::fprintf(stderr, "salt side %d flip %d boundary %d frame %u status %08x/%08x\n",
                                 side, flip, boundary, frame, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                if (!next[0]) break;
                if (next[0] != wake || frame == 149) return 2;
                entry = wake;
            }
        }
    // Exercise a missing list member, insertion of a process other than the caller, and both sprite depths.
    for (int side : {-1, 0, 1}) {
        if (!prepare(a, side, false) || !prepare(b, side, false)) return 2;
        for (const auto *name : {"insert_special_objlist", "delete_special_objlist", "delete_special_objlist",
                                 "sp_create_obj", "sp_create_shadow"}) {
            for (auto *m : {&a, &b}) {
                if (!hooks(*m, m == &b)) return 2;
                auto &c = m->cpu;
                const auto proc = c.r[A13], other = proc + eq::mproc::PRCSIZ;
                wr_word(&c, proc + P::SP_PLYR_SIDE, side);
                wr_word(&c, other + P::SP_PLYR_SIDE, side);
                c.r[A0] = other;
                if (!call(&c, m->symbol(name))) return 2;
                if (m == &b && !gsp_native_find(m->symbol(name))->calls) return 2;
            }
            if (!same(a, b)) return 1;
        }
    }
    return 0;
}

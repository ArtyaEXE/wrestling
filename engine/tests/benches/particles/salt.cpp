#include "effect_bench.h"

namespace {
using namespace particle_bench;
namespace P = eq::special;
namespace W = eq::plyr;
namespace D = eq::display;

bool prepare(machine::Machine &m, int side, bool flip)
{
    if (!m.load_state("ladder.state")) return false;
    auto &c = m.cpu;
    game_ram_bytes = m.ram.data();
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

} // namespace

int check_salt()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (const auto *shot : {"yok_salt_spray", "SPECIAL::und_spirit_pull", "SPECIAL::und_spirit_push"})
    for (int side : {-1, 0, 1}) for (bool flip : {false, true})
        for (int boundary : {-256, -255, 255, 256, 0}) {
            if (!prepare(a, side, flip) || !prepare(b, side, flip)) return 2;
            auto entry = a.symbol(shot);
            const auto wake = a.symbol(std::string(shot) == "yok_salt_spray" ? "SPECIAL::__blk546.inring.wake" : "SPECIAL::__blk541.inring.wake");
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

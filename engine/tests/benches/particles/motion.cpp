#include "game/particles.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>

int check_motion()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::special;
    namespace D = eq::display;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    const auto sym = [&](const char *n) { return m.symbol(n); };
    const auto proc = sym("PRCSTR"), sprite = sym("OBJSTR"), shadow = sprite + D::OBSIZ;
    if (!proc || !sprite) return 2;
    auto &c = m.cpu;
    const auto blank = c;
    const auto process_ram = m.ram.begin() + (proc - machine::kRamBase) / 8;
    const auto object_ram = m.ram.begin() + (sprite - machine::kRamBase) / 8;
    unsigned cases = 0;
    for (const auto *name : {"sp_velocity_add", "sp_standard_bounce", "sp_update_pos", "sp_update_pos_single"})
        for (uint32_t depth : {0x5abffffu, 0x5ac0000u, 0x5ac0001u, 0xfff17755u})
            for (uint32_t height : {0xfffeffffu, 0xffff0000u, 0xffff0001u, 0x7fffffffu})
                for (uint32_t vy : {0u, 1u, 0xfffffffbu, 0x80000000u})
                    for (unsigned bits = 0; bits < 4; ++bits) {
                        std::array<uint32_t, 33> expected_regs;
                        std::array<uint8_t, eq::mproc::PRCSIZ / 8> expected_process;
                        std::array<uint8_t, 2 * D::OBSIZ / 8> expected_objects;
                        for (bool cpp : {false, true}) {
                            gsp_native_clear();
                            if (cpp && !register_particle_motion(sym, error)) return 2;
                            c = blank;
                            for (unsigned i = 0; i < 32; ++i) c.r[i] = (i + 1) * 0x1234567u;
                            c.r[A13] = proc;
                            c.r[SP] = sym("SPRCSTR");
                            gsp_set_st(&c, 0xf0000030);
                            std::fill_n(process_ram, expected_process.size(), 0xba);
                            std::fill_n(object_ram, expected_objects.size(), 0xb5);
                            wr_long(&c, proc + P::SP_OBJ, sprite);
                            wr_long(&c, proc + P::SP_SHADOW_OBJ, shadow);
                            wr_long(&c, proc + P::SP_OBJ_XPOS, 0x8abc5432);
                            wr_long(&c, proc + P::SP_OBJ_YPOS, height);
                            wr_long(&c, proc + P::SP_OBJ_ZPOS, depth);
                            wr_long(&c, proc + P::SP_OBJ_XVEL, 0x8888f124);
                            wr_long(&c, proc + P::SP_OBJ_YVEL, vy);
                            wr_long(&c, proc + P::SP_OBJ_ZVEL, 0x10000001);
                            wr_long(&c, proc + P::SP_GROUND_Y, 0xffff0000);
                            wr_long(&c, proc + P::SP_GRAVITY, 0x23456);
                            wr_word(&c, proc + P::SP_INRING, bits & 1);
                            wr_word(&c, proc + P::SP_OBJCONTROL, bits & 2 ? 0xffda : 0);
                            wr_word(&c, sym("PCNT"), bits >> 1);
                            if (!call(&c, sym(name))) return 2;
                            if (cpp && !gsp_native_find(sym(name))->calls) return 2;
                            std::array<uint32_t, 33> regs;
                            std::copy_n(c.r, 32, regs.begin());
                            regs.back() = gsp_get_st(&c);
                            if (!cpp) {
                                expected_regs = regs;
                                std::copy_n(process_ram, expected_process.size(), expected_process.begin());
                                std::copy_n(object_ram, expected_objects.size(), expected_objects.begin());
                            } else if (regs != expected_regs ||
                                       !std::equal(expected_process.begin(), expected_process.end(), process_ram) ||
                                       !std::equal(expected_objects.begin(), expected_objects.end(), object_ram)) {
                                std::fprintf(stderr, "%s z=%08x y=%08x vy=%08x bits=%u\n", name, depth, height, vy, bits);
                                for (unsigned i = 0; i < regs.size(); ++i) if (regs[i] != expected_regs[i])
                                    std::fprintf(stderr, "register %u %08x/%08x\n", i, expected_regs[i], regs[i]);
                                return 1;
                            }
                        }
                        ++cases;
                    }
    std::printf("%u particle motion and shadow cases match\n", cases);
    return 0;
}

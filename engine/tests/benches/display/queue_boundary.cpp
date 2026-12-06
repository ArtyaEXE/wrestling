#include "../machine_compare.h"
#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"

// QDMAN's busy test compares the previous queue count + 1. At INT32_MAX the addition overflows: the translated
// code still takes the busy path because jrgt after addk tests the signed previous (>= 0), while a signed test of
// the sum would fall through. These cases pin the original's branch: the carry state of addk and the untouched A1.
int check_queue_boundary()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto &c = m.cpu;
    const auto initial = c;
    unsigned cases = 0;
    constexpr uint32_t untouched = 0x12345001u;
    for (uint32_t previous : {0u, 1u, 0x7FFFFFFEu, 0x7FFFFFFFu}) {
        c = initial;
        std::fill(m.ram.begin(), m.ram.end(), 0);
        game_ram_bytes = m.ram.data();
        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12345000u + i * 4;
        c.r[SP] = eq::sys::STCKST;
        gsp_set_st(&c, 0x30);
        c.r[A1] = untouched;
        c.r[A4] = eq::sys::STCKST - 64;  // the legacy command cursor
        c.r[B0 + 13] = previous;
        if (!enqueue_sprite(&c, 0x00000000u)) return 2;
        const auto result = previous + 1u;
        const auto overflow = (~(previous ^ 1u) & (previous ^ result)) >> 31;
        if (c.r[B0 + 13] != result) {
            std::fprintf(stderr, "previous %08x: count %08x\n", previous, c.r[B0 + 13]);
            return 1;
        }
        if (c.r[A1] != untouched) {
            std::fprintf(stderr, "previous %08x: the busy path changed A1 to %08x\n", previous, c.r[A1]);
            return 1;
        }
        const auto st = gsp_get_st(&c);
        if ((c.n != (result >> 31)) || (c.z != (result == 0)) || (c.v != overflow) ||
            (c.c != (previous == 0xFFFFFFFFu))) {
            std::fprintf(stderr, "previous %08x: status %08x\n", previous, st);
            return 1;
        }
        ++cases;
    }
    std::printf("%u busy queue tests match the signed previous of the translated branch\n", cases);
    return 0;
}

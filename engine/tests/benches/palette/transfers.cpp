#include "../machine_compare.h"
#include "game/palette.h"
#include "xlat/eq.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::sys;
struct Case {
    bool enqueue, screen;
    unsigned occupied, colors, dest;
};
}

int check_transfers()
{
    machine::Machine a, b, direct;
    std::string error;
    for (auto *m : {&a, &b, &direct})
        if (!m->init("../../xlat", error)) return 2;
    std::vector<Case> cases;
    for (unsigned occupied : {0u, 1u, 29u, 59u, 60u})
        for (unsigned count : {0u, 2u, 511u}) cases.push_back({true, false, occupied, count, 13});
    for (unsigned occupied : {0u, 1u, 3u, 60u}) for (bool screen : {false, true})
        for (unsigned count : {1u, 2u, 3u, 4u, 7u, 8u, 9u, 255u, 256u, 511u, 512u, 65535u})
            for (unsigned dest : {0x100u, 0x7fffu}) cases.push_back({false, screen, occupied, count, dest});
    for (const auto test : cases) {
        for (auto *m : {&a, &b, &direct}) {
            auto &c = m->cpu;
            gsp_native_clear();
            gsp_ram = m->ram.data();
            std::fill(m->ram.begin(), m->ram.end(), 0);
            std::fill(m->colram.begin(), m->colram.end(), 0x4422);
            gsp_set_st(&c, 0x30);
            c.c = test.colors & 1;
            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xbd320000u + i * 47;
            c.r[SP] = P::STCKST;
            auto sym = [&](const char *name) { return m->symbol(name); };
            const auto queue = sym("PALTRAM"), data = sym("OBJSTR");
            for (unsigned i = 0; i < 1024; ++i) wr_word(&c, data + i * 16, 0xc87f + i * 379);
            for (unsigned i = 0; i < P::NUMPALT; ++i) {
                const auto slot = queue + i * P::PALTSIZ;
                // Leave an occupied suffix after the first hole.
                wr_word(&c, slot, i == test.occupied ? 0 : test.colors ? test.colors : 17);
                wr_long(&c, slot + P::PALSRC, i == 1 ? slot : data + i * 16);
                wr_word(&c, slot + P::PALDEST, test.dest);
            }
            c.r[A0] = data;
            c.r[A1] = test.dest;
            c.r[A2] = test.colors;
            video::Screen screen;
            screen.colors = m->colram.data();
            if (m == &b && !register_palette_queue(sym, error)) return 2;
            native::set_screen(m != &a && test.screen ? &screen : nullptr);
            if (m == &direct) {
                bind_palette_queue({sym, error});
                std::array<uint32_t, 32> registers;
                std::copy_n(c.r, registers.size(), registers.begin());
                const auto status = gsp_get_st(&c);
                if (test.enqueue) {
                    const bool queued = queue_palette_transfer(&c, data, test.dest, test.colors);
                    if (queued != (test.occupied < P::NUMPALT)) return 1;
                } else {
                    transfer_pending_palettes(&c);
                }
                native::set_screen(nullptr);
                if (!error.empty() || !std::equal(registers.begin(), registers.end(), c.r) || gsp_get_st(&c) != status)
                    return 1;
                continue;
            }
            const auto entry = sym(test.enqueue ? "pal_set" : "pal_transfer");
            const bool ran = gsp_call(&c, entry);
            native::set_screen(nullptr);
            if (!ran || (m == &b && !gsp_native_find(entry)->calls)) return 2;
        }
        if (!machine_comparison::same(a, b) || !machine_comparison::same(a, direct, 256, UINT32_MAX, 0)) {
            std::fprintf(stderr, "palette %s slots %u count %u destination %x screen %d status %08x/%08x\n",
                         test.enqueue ? "queue" : "vblank", test.occupied, test.colors, test.dest, test.screen,
                         gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
            return 1;
        }
    }
    std::printf("%zu palette queue and vblank transfers matched on both C++ entries\n", cases.size());
    return 0;
}

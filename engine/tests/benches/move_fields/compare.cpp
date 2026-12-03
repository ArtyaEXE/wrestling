#include "game/game.h"
#include "machine/machine.h"
#include "native/native.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv)
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (argc < 2 || !m.init("../../xlat", error) ||
        !native::register_all([&](const char *name) { return m.symbol(name); }, error)) {
        std::fprintf(stderr, "move field bench setup: %s\n", error.c_str());
        return 2;
    }
    const auto wrestler = m.symbol("SPRCSTR");
    if (!wrestler) return 2;
    const auto blank = m.cpu;
    const auto registered = gsp_native_count;
    const struct { uint8_t fill, word, wide; bool sign; uint32_t initial_flags, loop_counter; } samples[] = {
        {0, 16, 32, true, 0, 0}, {0xff, 16, 32, true, 0xffff, 1}, {0xaa, 16, 32, false, 0x8000, 2},
        {0x55, 16, 32, true, eq::anim::MODE_STATUS | eq::display::M_FLIPH, 3},
        {0x80, 16, 32, false, eq::anim::MODE_STATUS, 0xffff}, {0x7f, 16, 32, true, eq::display::M_FLIPH, 4},
        {1, 8, 8, true, 0x80, 0xfe}, {0x55, 17, 17, true, 0x10000, 0x10000}, {0xaa, 1, 1, false, 0, 1},
        {0x33, 32, 32, true, 0x80000000u, 0x7fffffffu}, {0, 32, 32, false, 0, 0xffffffffu}
    };
    unsigned comparisons = 0;
    auto &c = m.cpu;
    auto expected_ram = m.ram;
    for (int arg = 1; arg < argc; ++arg) {
        const auto address = static_cast<uint32_t>(std::strtoul(argv[arg], nullptr, 16));
        const auto *entry = gsp_native_find_entry(address);
        if (!entry) return 2;
        for (const auto &sample : samples) {
            for (unsigned flags = 0; flags < 16; ++flags) {
                gsp_t expected{};
                for (bool cpp : {false, true}) {
                    gsp_native_count = cpp ? registered : 0;
                    c = blank;
                    c.trace = nullptr;
                    gsp_set_st(&c, flags << 28);
                    c.fs[0] = sample.word;
                    c.fs[1] = sample.wide;
                    c.fe[0] = c.fe[1] = sample.sign;
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x98765432u + i * 0x123457u;
                    c.r[game::A13] = wrestler;
                    c.r[game::SP] = eq::sys::STCKST;
                    std::fill(m.ram.begin(), m.ram.end(), sample.fill);
                    for (auto field : {eq::plyr::ANIMODE, eq::plyr::OBJ_CONTROL})
                        gsp_wr(&c, wrestler + field, sample.word, sample.initial_flags);
                    gsp_wr(&c, wrestler + eq::plyr::USR_VAR1, sample.word, sample.loop_counter);
                    const auto calls = entry->calls;
                    if (!gsp_call(&c, address) || c.pc != kGspBack || c.r[game::SP] != eq::sys::STCKST ||
                        entry->calls != calls + (cpp ? 1 : 0)) {
                        std::fprintf(stderr, "unexpected entry or return at %08X (native=%d)\n", address, cpp);
                        return 1;
                    }
                    if (!cpp) {
                        expected = c;
                        std::copy(m.ram.begin(), m.ram.end(), expected_ram.begin());
                    } else if (std::memcmp(c.r, expected.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&expected) ||
                               m.ram != expected_ram) {
                        std::fprintf(stderr, "%08X: mismatch at flags %x, widths %u/%u, value %08X, counter %08X\n",
                                     address, flags, sample.word, sample.wide, sample.initial_flags, sample.loop_counter);
                        return 1;
                    }
                }
                ++comparisons;
            }
        }
    }
    std::printf("%u comparisons across %d field actions matched registers, status, RAM and return\n",
                comparisons, argc - 1);
    return 0;
}

#include "game/dirq.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
int check_port_maps(wwf::machine::Machine &board)
{
    using namespace wwf::game;
    auto &c = board.cpu;
    gsp_native_clear();
    c.trace = nullptr;
    c.r[SP] = wwf::eq::sys::STCKST;
    gsp_set_st(&c, 0x30);
    const char *ports[] = {"_coin_addr", "_switch_addr", "_switch2_addr", "_watchdog_addr", "_dipswitch_addr",
                           "_sound_addr", "_soundirq_addr", "_coin_counter_addr"};
    for (unsigned mode = 0; mode < 5; ++mode) {
        c.r[A0] = mode;
        if (!call(&c, board.symbol("SetAddresses"))) return 2;
        std::array<uint32_t, std::size(ports)> expected{};
        const auto vmux = board.vmux;
        for (size_t i = 0; i < expected.size(); ++i) {
            const auto slot = board.symbol(ports[i]);
            expected[i] = rd_long(&c, slot);
            wr_long(&c, slot, 0);
        }
        board.vmux = 7;
        if (!board.set_io_map(mode) || board.vmux != vmux) return 1;
        for (size_t i = 0; i < expected.size(); ++i) {
            if (rd_long(&c, board.symbol(ports[i])) != expected[i]) return 1;
        }
    }
    if (board.set_io_map(5) || board.vmux != 4) return 1;
    std::puts("Five I/O maps match all eight original ports and the selector");
    return 0;
}

int check_trap_vectors(wwf::machine::Machine &board, std::string &error)
{
    using namespace wwf::game;
    std::array<uint32_t, 32> expected{};
    auto &c = board.cpu;
    for (int number = 0; number < 32; ++number)
        expected[number] = rd_long(&c, 0xffffffe0u - 32u * number);
    const auto vector_area = board.rom.end() - 32 * sizeof(uint32_t);
    const auto replacement = board.symbol("SUCIDE");
    std::memcpy(&*vector_area, &replacement, sizeof replacement);
    if (gsp_trap_target(&c, 31) != replacement) return 1;
    if (!board.bind_trap_vectors(error)) return 2;
    std::fill(vector_area, board.rom.end(), 0);
    gsp_reset(&c);
    if (c.pc != expected[0]) return 1;
    constexpr uint32_t status = GSP_ST_IE | GSP_ST_PBX | 0x30u;
    constexpr uint32_t stack = wwf::eq::sys::STCKST;
    for (int number = 0; number < 32; ++number) {
        c.r[SP] = stack;
        gsp_set_st(&c, status);
        gsp_trap(&c, number, kGspBack);
        if (c.pc != expected[number] || (c.st_rest & (GSP_ST_IE | GSP_ST_PBX)) ||
            c.r[SP] != stack - 64 || rd_long(&c, stack - 32) != kGspBack || rd_long(&c, stack - 64) != status)
            return 1;
    }
    std::puts("32 C++ trap destinations and frames matched with the ROM vectors removed");
    return 0;
}
} // namespace

int check_switches()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    const auto words = sym("PRCSTR"), bottom = sym("swstackbot"), stack = sym("swstack_p");
    auto &c = m.cpu;
    const auto initial = c;
    unsigned count = 0;
    for (auto state : {1u, 0xffffu})
        for (auto coins : {0u, 0xffffu, 0xffefu, 0x100u, 0x2020u})
            for (auto dip : {0u, 1u})
                for (auto previous : {0u, ~0u, 0x8f0f1234u})
                    for (auto older : {0x7fffffffu, ~0u, 0x0100ffffu})
                        for (auto space : {0u, 1u, 2u, 16u}) {
                            std::vector<uint8_t> ram;
                            std::array<uint32_t, 32> regs;
                            uint32_t status = 0, noise = 0;
                            for (bool cpp : {false, true}) {
                                c = initial;
                                gsp_native_clear();
                                if (cpp && !register_frame_interrupt(sym, error)) return 2;
                                std::fill(m.ram.begin(), m.ram.end(), 0x35);
                                gsp_set_st(&c, 0xf0000030u);
                                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xff00a0u + 13 * i;
                                c.r[SP] = eq::sys::STCKST;
                                wr_word(&c, sym("GAMSTATE"), state);
                                wr_long(&c, sym("_dipswitch_addr"), words);
                                wr_long(&c, sym("_coin_addr"), words + 16);
                                wr_long(&c, sym("_switch_addr"), words + 32);
                                // HCOUNT advances on reads. This also checks the otherwise discarded secondary input.
                                wr_long(&c, sym("_switch2_addr"), eq::gsp::HCOUNT);
                                wr_word(&c, words, dip);
                                wr_word(&c, words + 16, coins);
                                wr_word(&c, words + 32, 0x315a);
                                wr_long(&c, sym("swtemp1"), previous);
                                wr_long(&c, sym("swtemp2"), older);
                                wr_long(&c, stack, bottom + 16 * space);
                                m.hcount_seed = 42;
                                if (!gsp_call(&c, sym("switch_stack"))) return 2;
                                if (!cpp) {
                                    ram = m.ram;
                                    std::copy_n(c.r, 32, regs.begin());
                                    status = gsp_get_st(&c);
                                    noise = m.hcount_seed;
                                } else if (ram != m.ram || !std::equal(regs.begin(), regs.end(), c.r) ||
                                           status != gsp_get_st(&c) || noise != m.hcount_seed) {
                                    std::fprintf(stderr, "switches state=%x coins=%x dip=%x previous=%x older=%x capacity=%u RAM=%d flags=%x/%x\n",
                                                 state, coins, dip, previous, older, space, ram == m.ram, status, gsp_get_st(&c));
                                    return 1;
                                }
                            }
                            ++count;
                        }
    std::printf("%u switch samples match debounce, event ordering, partial batches and board reads\n", count);
    if (const int result = check_port_maps(m)) return result;
    return check_trap_vectors(m, error);
}

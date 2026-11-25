#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_text_render(const native::SymbolLookup &, std::string &);
}
int check_text_render()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto create = sym("BEGINOBJP"), other = sym("PRCSLP"), left = sym("__blk28#left_justify");
    const std::vector<std::vector<unsigned>> samples = {
        {}, {32, 32}, {1, 1, 1}, {65}, {0x80, 0xff, 0xc1, 65, 66}, {1, 65, 32, 0xff, 1, 1, 66, 32, 65}};
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {sym("print_string"), sym("print_string2"), sym("print_string2b"), left})
        for (unsigned idx = 0; idx < samples.size(); idx++)
            for (unsigned mode = 0; mode < 4; mode++)
                for (unsigned flags : {0x30u, 0xf0000030u}) {
                    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                            [&](auto &x) { return x.start <= addr && addr < x.end; });
                    if (mod == gsp_modules + gsp_nmodules) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    gsp_set_st(&c, flags);
                    c.r[15] = 0x01278000;
                    gsp_push(&c, kGspBack);
                    const uint32_t buf = addr == sym("print_string") ? sym("message_buffer") : 0x01217000;
                    c.r[4] = addr == sym("print_string") ? 0x01260000 : buf;
                    auto word = [&](const char *name, unsigned val) { gsp_wr(&c, sym(name), 16, val); };
                    auto longs = [&](const char *name, unsigned val) { gsp_wr(&c, sym(name), 32, val); };
                    word("mess_cursx", mode & 1 ? 0xffc0 : 0x7ffd);
                    word("mess_cursx2", mode & 1 ? 0x8040 : 0x1a);
                    word("mess_cursy", mode & 1 ? 0x8020 : 5);
                    word("mess_spacing", mode & 2 ? 0xfffd : 6);
                    word("mess_space_width", mode & 1 ? 0xfffe : 10);
                    word("mess_line_spacing", mode & 1 ? 0xfff5 : 15);
                    word("IGNORE_CHAR_WIDTH", mode & 1);
                    word("mess_objid", mode & 2 ? 0xf987 : 0x0702);
                    longs("mess_justify", mode & 2 ? other : left);
                    longs("message_palette", 0x12345678);
                    longs("message_ascii", 0x01220000);
                    for (unsigned i = 0; i < 256; i++)
                        gsp_wr(&c, 0x01220000 + i * 32, 32, (i == 0xff || i == 66) ? 0 : 0x01230000 + i * 32);
                    for (unsigned i = 0; i < samples[idx].size(); i++)
                        gsp_wr(&c, buf + i * 8, 8, samples[idx][i]);
                    gsp_wr(&c, buf + static_cast<unsigned>(samples[idx].size()) * 8, 8, 0);
                    c.pc = addr;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<State> &events) {
                        for (unsigned i = 0; i < 1000 && c.pc != kGspBack && !c.stop; i++) {
                            if (c.pc >= mod->start && c.pc < mod->end) {
                                c.budget = 5000;
                                mod->fn(&c);
                                continue;
                            }
                            State e{};
                            e[0] = c.pc;
                            e[1] = gsp_get_st(&c);
                            e[2] = gsp_rd(&c, c.r[15], 32);
                            std::copy_n(c.r, 32, e.begin() + 3);
                            events.push_back(e);
                            if (c.pc == create) {
                                c.r[8] = 0x01240000u + events.size() * 0x300;
                                c.r[4] = 0xabcd;
                                gsp_wr(&c, c.r[8] + 0x130, 16, mode & 2 ? 0xfffc : 3 + events.size());
                            } else if (c.pc == other) {
                                word("mess_cursx2", 0x8010u + events.size());
                            } else
                                return false;
                            c.pc = gsp_pop(&c);
                        }
                        return c.pc == kGspBack && !c.stop;
                    };
                    std::vector<State> actual, want;
                    gsp_native_clear();
                    if (!run(want)) return 2;
                    auto expected = m.ram;
                    auto wanted = c;
                    std::copy(ram.begin(), ram.end(), m.ram.begin());
                    c = initial;
                    if (!game::register_text_render(sym, error) || !run(actual)) {
                        printf("run: %s pc=%x\n", error.c_str(), c.pc);
                        return 2;
                    }
                    if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf("mismatch addr=%x text=%u mode=%u flags=%x RAM=%d events=%zu/%zu final st=%x/%x\n",
                               addr, idx, mode, flags, m.ram == expected, actual.size(), want.size(),
                               gsp_get_st(&c), gsp_get_st(&wanted));
                        for (size_t j = 0; j < std::min(actual.size(), want.size()); j++)
                            if (actual[j] != want[j]) {
                                for (int k = 0; k < 35; k++)
                                    if (actual[j][k] != want[j][k])
                                        printf("event %zu field %d %x/%x\n", j, k, actual[j][k], want[j][k]);
                                break;
                            }
                        return 1;
                    }
                    count++;
                }
    printf("%u complete string flows match call boundaries, RAM, registers and flags\n", count);
    return 0;
}

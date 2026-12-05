#include "../machine_compare.h"
#include "game/objects.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace D = eq::display;
struct State {
    std::array<uint32_t, 32> regs;
    uint32_t flags;
    std::vector<uint8_t> ram;
    std::vector<std::array<uint32_t, 4>> errors;
};
std::vector<std::array<uint32_t, 4>> logged;
int diagnostic(gsp_t *c)
{
    logged.push_back({c->r[A0], c->r[A1], c->r[A2], c->r[SP]});
    return 0; // Run the real ERRORLOG too.
}
}

int check_pool()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string err;
    if (!m.init("../../xlat", err)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto initial = c;
    const auto first = sym("OBJSTR"), sp = eq::sys::STCKST;
    const auto object = first + 5 * D::OBSIZ;
    unsigned runs = 0;
    for (auto name : {"GETOBJ", "FREEOBJ", "INSOBJ", "INSBOBJ", "DELOBJ", "DELOBJA8", "DELBOBJ", "obj_del1c", "obj_delc"})
        for (unsigned length : {0u, 1u, 4u})
            for (int pos : {-32768, -1, 0, 1, 32767})
                for (unsigned which = 0; which < 4; ++which) {
                    State ref{};
                    const bool delete_case = std::string_view(name) == "DELOBJ";
                    const unsigned depth = which & 1 ? 4 : 1;
                    const auto caller = which & 2 ? sym("mainlp") : kGspBack;
                    for (unsigned backend = 0; backend < (delete_case ? 3u : 2u); ++backend) {
                        const bool cpp = backend != 0, direct = backend == 2;
                        gsp_native_clear();
                        if ((cpp && !register_object_lists(sym, err)) ||
                            !gsp_native_register(sym("ERRORLOG"), 1, diagnostic, "test object errors")) return 2;
                        c = initial;
                        std::fill(m.ram.begin(), m.ram.end(), 0xab);
                        if (cpp && !m.bind_object_pool(err)) return 2;
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x00500000u + i * 33;
                        c.r[SP] = sp;
                        gsp_set_st(&c, which & 1 ? 0xf0000030u : 0x30u);
                        const bool background = std::string(name) == "DELBOBJ" || std::string(name) == "INSBOBJ";
                        const auto list = sym(background ? "BAKLST" : "OBJLST");
                        wr_long(&c, list, length ? first : 0);
                        wr_long(&c, sym("OFREE"), which & 1 ? object + D::OBSIZ : 0);
                        wr_long(&c, object + D::OBSIZ, first + 7 * D::OBSIZ);
                        for (unsigned i = 0; i < length; ++i) {
                            const auto node = first + i * D::OBSIZ;
                            wr_long(&c, node, i + 1 < length ? node + D::OBSIZ : 0);
                            wr_word(&c, node + D::OID, i == 1 || i == 2 ? 0xff81 : 0xff80 + i);
                            wr_word(&c, node + D::OZPOS, i < 3 ? 0 : 1);
                            wr_word(&c, node + D::OYPOS, int(i) - 1);
                        }
                        wr_word(&c, object + D::OZPOS, which & 2 ? 0 : pos);
                        wr_word(&c, object + D::OYPOS, pos);
                        c.r[A0] = object;
                        if (std::string(name).find("DEL") == 0)
                            c.r[A0] = which == 3 ? 0 : first + which * D::OBSIZ;
                        c.r[A8] = c.r[A0];
                        if (std::string(name) == "DELOBJA8") c.r[A0] = 0;
                        if (std::string(name).find("obj_del") == 0) {
                            c.r[A0] = which < 2 ? 0x1234ff81u : static_cast<uint32_t>(pos);
                            c.r[A1] = which & 1 ? 0x0fu : 0;
                        }
                        logged.clear();
                        if (direct) {
                            if (!remove_foreground_object(&c, c.r[A0], depth, caller) || c.r[SP] != sp) return 2;
                            if (which < length && which != 3 && rd_long(&c, sp - 32 * depth) != 0xababababu) return 1;
                        } else {
                            if (delete_case) {
                                c.r[SP] -= 32 * (depth - 1);
                                gsp_push(&c, caller);
                                if (!gsp_run_until(&c, sym(name), caller)) return 2;
                                c.r[SP] += 32 * (depth - 1);
                            } else if (!gsp_call(&c, sym(name))) return 2;
                            if (cpp && !gsp_native_find(sym(name))->calls) return 2;
                        }
                        State got{};
                        std::copy_n(c.r, 32, got.regs.begin());
                        got.flags = gsp_get_st(&c);
                        got.ram = machine_comparison::ram_image(m);
                        // Discarded PUSH and CALL words below the returned SP.
                        const auto end = (sp - machine::kRamBase) / 8;
                        std::fill(got.ram.begin()+end-128,got.ram.begin()+end,0);
                        got.errors = logged;
                        if (!cpp) ref = std::move(got);
                        else if (got.regs != ref.regs || got.flags != ref.flags || got.ram != ref.ram || got.errors != ref.errors) {
                            std::fprintf(stderr, "%s list=%u position=%d case=%u flags=%x/%x RAM=%d errors=%d\n",
                                name,length,pos,which,got.flags,ref.flags,got.ram==ref.ram,got.errors==ref.errors);
                            return 1;
                        }
                    }
                    ++runs;
                }
    std::printf("%u object pool operations matched on links, slot bytes, registers, flags and diagnostics\n",runs);
    return 0;
}

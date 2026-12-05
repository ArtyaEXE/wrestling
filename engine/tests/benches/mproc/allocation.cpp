#include "../machine_compare.h"
#include "game/mproc.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
std::vector<std::array<uint32_t,4>> logged;
int diagnostic(gsp_t *c)
{
    logged.push_back({c->r[A0],c->r[A1],c->r[A2],c->r[SP]});
    return 0;
}
}

int check_allocation()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::mproc;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    const auto sym = [&](const char *name) { return m.symbol(name); };
    const auto active = sym("ACTIVE"), normal = sym("PRCSTR"), super = sym("SPRCSTR");
    auto &c = m.cpu;
    const auto initial = c;
    unsigned count = 0;
    for (const std::string name : {"GETPRC", "GETSPRC", "GETPRC_INSERT", "XFERPROC"})
        for (auto parent : {normal, normal + P::PRCSIZ, normal + 5 * P::PRCSIZ})
            for (unsigned available = 0; available < 4; ++available)
                for (auto pc : {eq::sys::ROM - 1u, eq::sys::ROM, sym("mainlp")})
                    for (unsigned flags : {0x30u, 0xf0000030u}) {
                        std::array<uint32_t,32> expected_regs;
                        std::vector<uint8_t> expected_ram;
                        decltype(logged) expected_log;
                        uint32_t expected_flags = 0;
                        const unsigned backends = name == "GETPRC" ? 3 : 2;
                        for (unsigned backend = 0; backend < backends; ++backend) {
                            const bool cpp = backend != 0, direct = backend == 2;
                            c = initial;
                            gsp_native_clear();
                            if ((cpp && !register_process_lifecycle(sym,error)) ||
                                !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"process allocation errors")) return 2;
                            logged.clear();
                            std::fill(m.ram.begin(),m.ram.end(),0xab);
                            if (cpp && !m.bind_process_pool(error)) return 2;
                            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x00612300 + i * 47;
                            c.r[SP] = eq::sys::STCKST;
                            gsp_set_st(&c,flags);
                            wr_long(&c, active, normal);
                            wr_long(&c, normal, normal + P::PRCSIZ);
                            wr_long(&c, normal + P::PRCSIZ, 0);
                            const auto fresh = normal + 3 * P::PRCSIZ;
                            wr_long(&c, sym("FREE"), available & 1 ? fresh : 0);
                            wr_long(&c, sym("SFREE"), available & 2 ? super : 0);
                            wr_long(&c, fresh, fresh + P::PRCSIZ);
                            wr_long(&c, super, super + P::SPRCSIZ);
                            wr_long(&c, c.r[SP] + 32, 0x1234abcd);
                            c.r[A0] = available & 1 ? fresh : super;
                            c.r[A1] = 0x023b;
                            c.r[A7] = pc;
                            c.r[A13] = parent;
                            if (direct) {
                                if (!create(&c, c.r[A1], c.r[A7]) || c.r[SP] != eq::sys::STCKST) return 2;
                                if ((available & 1) && pc >= eq::sys::ROM &&
                                    rd_long(&c, c.r[SP] - 32) != 0xababababu) return 1;
                            } else {
                                if (!gsp_call(&c, sym(name.c_str()))) return 2;
                                if (cpp && !gsp_native_find(sym(name.c_str()))->calls) return 2;
                            }
                            const auto end = (eq::sys::STCKST - machine::kRamBase) / 8;
                            std::fill(m.ram.begin()+end-128,m.ram.begin()+end,0);
                            if (!cpp) {
                                expected_ram = m.ram;
                                std::copy_n(c.r,32,expected_regs.begin());
                                expected_log = logged;
                                expected_flags = gsp_get_st(&c);
                            } else if (!machine_comparison::same_ram(expected_ram, m) || !std::equal(expected_regs.begin(),expected_regs.end(),c.r) ||
                                       expected_log!=logged || expected_flags!=gsp_get_st(&c)) {
                                std::fprintf(stderr, "%s parent=%x available=%u pc=%x memory=%d error=%d flags=%x/%x\n",
                                    name.c_str(),parent,available,pc,machine_comparison::same_ram(expected_ram, m),expected_log==logged,
                                    gsp_get_st(&c),expected_flags);
                                return 1;
                            }
                        }
                        ++count;
                    }
    std::printf("%u creations and transfers match slot order, process stacks, inherited locals and errors\n",count);

    for (unsigned saved : {0u, 8u}) {
        decltype(logged) expected_log;
        for (bool typed : {false, true}) {
            c = initial;
            gsp_native_clear();
            if (!register_process_lifecycle(sym,error) ||
                !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"process allocation errors")) return 2;
            logged.clear();
            std::fill(m.ram.begin(),m.ram.end(),0xab);
            gsp_set_st(&c,0x30);
            c.r[A13] = normal;
            c.r[SP] = eq::sys::STCKST;
            wr_long(&c,sym("FREE"),0);
            const auto wake = sym("mainlp");
            const ProcessLocals caller{11,22,33,44};
            const ProcessLocals child{1,2,3,4};
            publish_process_locals(&c,caller);
            if (typed) {
                const auto slot = create_child_with_diagnostics(&c,normal,0x023b,wake,child,saved);
                const auto restored = current_process_locals(&c);
                if (!slot || *slot != 0 || logged != expected_log || c.r[SP] != eq::sys::STCKST ||
                    c.r[A13] != normal || restored.a8 != caller.a8 || restored.a9 != caller.a9 ||
                    restored.a10 != caller.a10 || restored.a11 != caller.a11) return 1;
            } else {
                publish_process_locals(&c,child);
                c.r[SP] -= saved * 32;
                if (!create(&c,0x023b,wake) || c.r[A0] != 0 || logged.size() != 1 || logged[0][2] != 4)
                    return 2;
                expected_log = logged;
            }
        }
    }
    std::puts("Full-pool child requests preserved the caller and both diagnostic frame depths");
    return 0;
}

#include "../machine_compare.h"
#include "xlat/eq.h"
#include <vector>

namespace wwf::game {
bool register_attract_scenes(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
uint32_t resume, volume;
int pause(gsp_t *c) { resume = gsp_pop(c); c->pc = kGspBack; return 1; }
int adjust(gsp_t *c)
{
    if (c->r[A0] != eq::audit::ADJVOLUME) { c->stop = 1; return 1; }
    c->r[A0] = volume;
    return returns(c);
}
} // namespace

int check_button_wait()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    // Also exercise the real CMOS adjustment reader on the saved machine.
    constexpr uint32_t use_cmos = 0x10000;
    for (auto level : {0u, 1u, 255u, 256u, ~0u, use_cmos}) for (auto suppressed : {0u, 1u, 0x8000u})
        for (unsigned press : {1u, 2u, 4u}) for (unsigned player : {0u, 1u}) {
            std::vector<int> bytes[2];
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state")) return 2;
                gsp_ram = m->ram.data();
                auto &c = m->cpu;
                c.st_rest &= ~GSP_ST_IE;
                c.r[A10] = 3;
                c.r[A12] = c.r[SP] - 0x1200;
                wr_long(&c, c.r[A12], kGspBack);
                wr_word(&c, m->symbol("SOUNDSUP"), suppressed);
                wr_word(&c, m->symbol("PSTATUS"), 0); // Attract accepts inputs even before a player joins.
                wr_word(&c, m->symbol("TEMP"), 0x1357);
                m->user = &bytes[m == &b];
                m->sound_byte = [](void *ptr, int byte){ static_cast<std::vector<int> *>(ptr)->push_back(byte); };
            }
            auto entry = a.symbol("wait_on_butn");
            for (unsigned tick = 0; entry && tick <= 3; ++tick) {
                uint32_t expected = 0;
                for (auto *m : {&a, &b}) {
                    gsp_native_clear();
                    gsp_ram = m->ram.data();
                    auto &c = m->cpu;
                    auto sym = [&](const char *name){ return m->symbol(name); };
                    if ((m == &b && !register_attract_scenes(sym, error)) ||
                        !gsp_native_register(sym("PRCSLP"), 1, pause, "pause") ||
                        (level != use_cmos && !gsp_native_register(sym("GET_ADJ"), 1, adjust, "test volume"))) return 2;
                    const auto sw = sym("switches_cur");
                    for (unsigned bank = 0; bank < 4; ++bank) wr_word(&c, sw + 16*bank, 0);
                    if (tick == press) wr_word(&c, sw + rd_word(&c, sym("but_offs") + player*16), 1);
                    resume = 0;
                    volume = level;
                    if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                    if (m == &a) expected = resume;
                    else if (resume != expected || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
                }
                if (!machine_comparison::same(a,b) || bytes[0] != bytes[1] || a.cmos != b.cmos) {
                    std::fprintf(stderr, "volume %08x SOUNDSUP %x press %u player %u tick %u flags %08x/%08x\n",
                                 level, suppressed, press, player, tick, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                entry = expected;
            }
            if (entry || ((press < 4) == bytes[0].empty())) return 2;
        }
    return 0;
}

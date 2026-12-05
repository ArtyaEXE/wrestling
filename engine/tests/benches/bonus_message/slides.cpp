#include "../machine_compare.h"
#include "game/lifebar.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Diagnostic = std::array<uint32_t, 2>;
std::vector<Diagnostic> *errors;
uint32_t next;
int observe_error(gsp_t *c) { errors->push_back({c->r[A1], c->r[A2]}); return 0; }
int asleep(gsp_t *c) { next = gsp_pop(c); c->pc = kGspBack; return 1; }
int done(gsp_t *c) { next = 0; c->pc = kGspBack; return 1; }
}

int check_slides()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto initial = a.ram;
    unsigned cases = 0, boundaries = 0, diagnostics = 0, bytes = 0;
    for (auto label : {"xDAMAGE", "HITCOMBO", "SECWND09", "SUPER_1"}) for (unsigned side : {1u, 2u})
        for (unsigned value : {0u, 5u, 10u, 19u, 20u, 99u, 103u}) for (unsigned pool = 0; pool < 4; ++pool) {
            std::vector<Diagnostic> logs[2];
            std::vector<int> sound[2];
            const auto flag = a.symbol("MESSAGE_FLAGS") + (~side & 1u) * 16;
            for (auto *m : {&a,&b}) {
                m->ram = initial; game_ram_bytes = m->ram.data(); auto &c = m->cpu;
                gsp_set_st(&c, value & 1 ? 0xf0000030 : 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12346800 + i;
                auto sym = [&](const char *n){ return m->symbol(n); };
                c.r[SP] = eq::sys::STCKST; c.r[A13] = rd_long(&c, sym("ACTIVE"));
                c.r[A12] = c.r[A13] + eq::mproc::PRCSIZ - 32;
                c.r[A8] = sym(label); c.r[A9] = side;
                c.r[A10] = (c.r[A8] == sym("xDAMAGE") || c.r[A8] == sym("HITCOMBO")) ? value : 0;
                c.r[A11] = 200 + (value & 1);
                // Exhaust before the label or after one sprite. The original continues and logs missing deletions.
                if (pool == 1) wr_long(&c, sym("OFREE"), 0);
                if (pool == 2) wr_long(&c, rd_long(&c, sym("OFREE")), 0);
                if (pool == 3) wr_long(&c, sym("FREE"), 0);
                wr_word(&c, flag, 0x4567);
                m->user = &sound[m == &b];
                m->sound_byte = [](void *u, int v){ static_cast<std::vector<int> *>(u)->push_back(v); };
            }
            uint32_t entry = a.symbol("SPECIAL_MESSAGE");
            unsigned ticks = 0;
            while (entry && ticks < 52) {
                uint32_t observed = 0;
                for (auto *m : {&a,&b}) {
                    gsp_native_clear(); game_ram_bytes = m->ram.data(); auto &c = m->cpu;
                    auto sym = [&](const char *n){return m->symbol(n);};
                    errors = &logs[m == &b];
                    if ((m == &b && !register_bonus_message(sym, error)) ||
                        !gsp_native_register(sym("ERRORLOG"), 1, observe_error, "message diagnostic") ||
                        !gsp_native_register(sym("PRCSLP"), 1, asleep, "message sleep") ||
                        !gsp_native_register(sym("SUCIDE"), 1, done, "message exit")) return 2;
                    if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                    if (m == &a) observed = next;
                    else if (observed != next || !gsp_native_find(entry)->calls) return 1;
                }
                if (!machine_comparison::same(a,b) || a.cmos != b.cmos || logs[0] != logs[1] || sound[0] != sound[1]) {
                    std::fprintf(stderr, "%s side %u value %u pool %u step %u flags %08x/%08x errors %zu/%zu\n",
                                 label,side,value,pool,ticks,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size());
                    if (!logs[0].empty() && !logs[1].empty())
                        std::fprintf(stderr,"last diagnostic %08x/%08x code %u/%u\n", logs[0].back()[0],
                            logs[1].back()[0], logs[0].back()[1], logs[1].back()[1]);
                    return 1;
                }
                game_ram_bytes = a.ram.data();
                if (rd_word(&a.cpu, flag) != unsigned(observed != 0) ||
                    (observed && a.cpu.r[A0] != (ticks == 24 ? 50u : 1u))) return 2;
                entry = observed; ++ticks;
            }
            if (entry || ticks != 50) return 2;
            bytes += unsigned(sound[0].size()); diagnostics += unsigned(logs[0].size()); ++cases; boundaries += ticks;
        }
    std::printf("%u bonus announcements matched across %u boundaries, %u diagnostics and %u sound bytes\n",
                cases, boundaries, diagnostics, bytes);
    return bytes && diagnostics ? 0 : 2;
}

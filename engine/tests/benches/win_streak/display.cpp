#include "../machine_compare.h"
#include "game/lifebar.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Log = std::vector<std::array<uint32_t,2>>;
Log *diagnostics;
int observe(gsp_t *c) { diagnostics->push_back({c->r[A1],c->r[A2]}); return 0; }

bool seed_handles(machine::Machine &m, unsigned mask)
{
    auto &c = m.cpu;
    auto head = rd_long(&c,m.symbol("OBJLST"));
    for (unsigned i = 0; i < 3; ++i) {
        if (!head) return false;
        wr_long(&c,m.symbol("WINS_OBJ")+32*i, mask & (1u<<i) ? head : 0);
        head = rd_long(&c,head);
    }
    return true;
}
}

int check_display()
{
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error) ||
        !original.load_state("ladder.state") || !port.load_state("ladder.state")) return 2;
    const auto baseline = original.ram;
    unsigned cases = 0, exhausted = 0, missing = 0;
    for (auto name : {"do_win_streaks","streak_1","streak_2","replace_wins"}) {
        for (unsigned mode = 0; mode < 64; ++mode) {
            for (uint32_t value : {0u,1u,9u,10u,42u,98u,99u,100u,0xffffu,0x10009u,0x80000000u}) {
                Log logs[2];
                for (auto *m : {&original,&port}) {
                    auto &c = m->cpu;
                    auto sym = [&](const char *n) { return m->symbol(n); };
                    m->ram = baseline; game_ram_bytes = m->ram.data(); gsp_native_clear();
                    gsp_set_st(&c, mode & 1 ? 0xf0000030 : 0x30);
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x81396900+i;
                    c.r[A0] = value; c.r[SP] = eq::sys::STCKST;
                    c.r[A13] = rd_long(&c,sym("ACTIVE"));
                    wr_word(&c,sym("p1winstreak"),mode&1 ? 0 : value);
                    wr_word(&c,sym("p2winstreak"),mode&2 ? 0 : 42);
                    wr_word(&c,sym("match_winner"),mode&4 ? 2 : 1);
                    wr_word(&c,sym("PSTATUS"),mode&8 ? 3 : 0);
                    if (!seed_handles(*m,(mode>>1)&7)) return 2;
                    if (mode&16) wr_long(&c,sym("OFREE"),0);
                    if (mode&32) wr_long(&c,sym("OBJLST"),0);
                    diagnostics = &logs[m==&port];
                    if ((m==&port && !register_win_streaks(sym,error)) ||
                        !gsp_native_register(sym("ERRORLOG"),1,observe,"streak diagnostic")) {
                        std::fprintf(stderr,"%s\n",error.c_str()); return 2;
                    }
                    if (!call(&c,sym(name))) return m==&original ? 2 : 1;
                    if (m==&port && !gsp_native_find(sym(name))->calls) return 2;
                }
                if (!machine_comparison::same(original,port) || logs[0]!=logs[1]) {
                    std::fprintf(stderr,"%s mode %u streak %u ST %08x/%08x errors %zu/%zu\n",
                                 name,mode,value,gsp_get_st(&original.cpu),gsp_get_st(&port.cpu),logs[0].size(),logs[1].size());
                    return 1;
                }
                for (const auto &entry : logs[0]) {
                    exhausted += entry[1]==3; missing += entry[1]==1;
                }
                ++cases;
            }
        }
    }
    std::printf("%u streak displays matched, %u exhausted allocations and %u missing sprite reports\n",cases,exhausted,missing);
    return exhausted && missing ? 0 : 2;
}

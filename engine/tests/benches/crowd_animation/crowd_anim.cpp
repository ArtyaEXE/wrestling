#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_crowd_animation(const native::SymbolLookup &, std::string &);
}
namespace {
std::vector<std::array<uint32_t,4>> history;
uint32_t picture, status;

int animate(gsp_t *c)
{
    history.push_back({c->r[4], gsp_rd(c,c->r[4],32), gsp_rd(c,c->r[4]+32,16), c->r[15]});
    gsp_wr(c,c->r[4]+48,32,picture);
    c->n = status >> 1;
    c->z = status & 1u;
    return wwf::game::returns(c);
}
int log_error(gsp_t *c)
{
    history.push_back({c->r[0], c->r[1], c->r[2], c->r[15]});
    c->r[1] = 12;
    c->r[2] = 19;
    c->r[3] = 45;
    c->r[4] = 53;
    c->r[5] = 70;
    gsp_set_st(c,0x30);
    return wwf::game::returns(c);
}
}

int check_crowd_anim()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto apply = sym("ANIBOBJ_B"), setup = sym("setup_back_anim");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= apply && apply < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto animator = sym("animate_back"), errorlog = sym("ERRORLOG");
    unsigned count = 0;
    for (auto addr : {apply, setup})
        for (auto control : {0u, 0x3fu, 0x40u, 0x8080u, 0x7fbfu, 0xffffu})
            for (unsigned index = 0; index < 4; index++)
                for (unsigned pattern = 0; pattern < 4; pattern++)
                    for (unsigned flags : {0x30u, 0xf0000030u}) {
                        const uint32_t images[] = {sym("D2ST2B03"), sym("FLASH1"), 0x077ffff0u, 0u};
                        auto pic = images[index];
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        for (int r = 0; r < 32; r++)
                            c.r[r] = 0x98765u + r * 17u;
                        c.r[12] = 0x01270000;
                        c.r[15] = 0x01278000;
                        gsp_set_st(&c, flags);
                        gsp_wr(&c, c.r[12], 32, kGspBack);
                        gsp_wr(&c, c.r[15], 32, kGspBack);
                        c.r[0] = pic;
                        c.r[8] = 0x01220000;
                        c.r[13] = 0x01210000;
                        gsp_wr(&c, c.r[8] + 0xf0, 16, control);
                        gsp_wr(&c, c.r[8] + 0xe0, 16, control ^ 0xf00f);
                        c.pc = addr;
                        c.budget = 500000;
                        auto initial = c;
                        auto ram = m.ram;
                        picture = pic;
                        status = pattern;
                        auto run = [&](bool cpp) {
                            gsp_native_clear();
                            if (cpp && !game::register_crowd_animation(sym,error)) return false;
                            if (!gsp_native_register(animator,1,animate,"test script step") ||
                                ((pattern & 1) && !gsp_native_register(errorlog,1,log_error,"test error log"))) return false;
                            history.clear();
                            return gsp_run_until(&c,addr,kGspBack) != 0;
                        };
                        if (!run(false)) return 2;
                        const auto wanted_history = history;
                        const auto expected = m.ram;
                        const auto wanted = c;
                        c = initial;
                        std::copy(ram.begin(),ram.end(),m.ram.begin());
                        if (!run(true)) return 2;
                        const auto sp = (initial.r[15] - machine::kRamBase)/8;
                        const bool same_ram = std::equal(m.ram.begin(),m.ram.begin()+sp-28,expected.begin()) &&
                                              std::equal(m.ram.begin()+sp,m.ram.end(),expected.begin()+sp);
                        if (!gsp_native_find(addr)->calls || !same_ram || history != wanted_history ||
                            std::memcmp(c.r,wanted.r,sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            std::fprintf(stderr, "crowd image %08x setup=%d control=%x st=%x/%x calls=%zu/%zu\n",
                                         pic,addr==setup,control,gsp_get_st(&c),gsp_get_st(&wanted),history.size(),wanted_history.size());
                            return 1;
                        }
                        count++;
                    }
    printf("%u complete flows match external calls, registers, flags, RAM and process return\n", count);
    return 0;
}

#include "../machine_compare.h"
#include "game/life_data_state.h"
#include "game/match_clock.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Error = std::array<uint32_t,2>;
std::vector<Error> *events;
int observe(gsp_t *c) { events->push_back({c->r[A1],c->r[A2]}); return 0; }
}

int check_clock_helpers()
{
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error)) return 2;
    unsigned calls=0, errors=0;
    for (unsigned slot=0; slot<=eq::game::NUM_WRES; ++slot) for (unsigned kind=0; kind<8; ++kind)
        for (unsigned trial=0; trial<16; ++trial) {
            for (auto *m : {&a,&b}) {
                auto sym=[&](const char *k){return m->symbol(k);};
                auto &c=m->cpu; gsp_native_clear(); game_ram_bytes=m->ram.data();
                gsp_set_st(&c,trial&1 ? 0xf0000030 : 0x30);
                for (unsigned i=0; i<32; ++i) c.r[i]=0x41000000+i;
                c.r[SP]=eq::sys::STCKST;
                for (unsigned i=0; i<eq::game::NUM_WRES; ++i) {
                    const auto player=sym("SPRCSTR")+i*eq::mproc::SPRCSIZ;
                    wr_long(&c,sym("process_ptrs")+32*i,(slot==i || ((trial&2) && i%2)) ? player : 0);
                    wr_word(&c,player+eq::plyr::PLYRMODE,kind&1 ? eq::plyr::MODE_DEAD : trial&4 ? 0xffffu : 0);
                    wr_word(&c,player+eq::plyr::STATUS_FLAGS,kind&2 ? eq::plyr::M_ZOMBIE : 0x8000);
                    const bool second=(bool(kind&4) != (bool(trial&8) && i!=slot));
                    wr_word(&c,player+eq::plyr::PLYR_SIDE,second ? 0xffffu : 0);
                }
                if (m==&b && !register_match_timer(sym,error)) return 2;
                const auto entry=sym("get_live_bits");
                if (!call(&c,entry) || (m==&b && !gsp_native_find(entry)->calls)) return 2;
                if (m==&b && life_data_state::active_teams(&c)!=c.r[A0]) return 1;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"roster slot %u kind %u trial %u\n",slot,kind,trial); return 1;
            }
            ++calls;
        }
    std::vector<uint32_t> digits{0,1,2,3,4,5,6,7,8,9};
    game_ram_bytes=a.ram.data();
    for (unsigned i=10; i<2048; ++i) {
        if (rd_long(&a.cpu,a.symbol("digit_tbl")+32*i)<eq::sys::ROM) { digits.push_back(i); break; }
    }
    if (digits.size()!=11) return 2;
    direct.ram=a.ram;
    for (auto tens : digits) for (auto ones : digits) for (unsigned trial=0; trial<4; ++trial) {
        std::vector<Error> logs[3];
        for (auto *m : {&a,&b,&direct}) {
            gsp_native_clear(); game_ram_bytes=m->ram.data(); auto &c=m->cpu;
            auto sym=[&](const char *k){return m->symbol(k);};
            gsp_set_st(&c,trial&1 ? 0xf0000030 : 0x30);
            for (unsigned i=0; i<32; ++i) c.r[i]=0x42000000+i;
            c.r[SP]=eq::sys::STCKST; c.r[A13]=sym("PRCSTR");
            const auto first=sym("OBJSTR"), second=first+(trial&2 ? 0 : eq::display::OBSIZ);
            wr_word(&c,first+eq::display::OCTRL,0xa55a);
            wr_word(&c,second+eq::display::OCTRL,0x5aa5);
            wr_long(&c,c.r[A13]+eq::mproc::PDATA+32,first);
            wr_long(&c,c.r[A13]+eq::mproc::PDATA,second);
            wr_word(&c,sym("match_time"),tens); wr_word(&c,sym("match_time")+16,ones);
            events=&logs[m==&a ? 0 : m==&b ? 1 : 2];
            if ((m==&b && !register_match_timer(sym,error)) || !gsp_native_register(sym("ERRORLOG"),1,observe,"digit error")) return 2;
            const auto entry=sym("update_timer");
            if (m==&direct) {
                if (!draw_clock_digits(&c,c.r[A13],0)) return 1;
                continue;
            }
            if (!call(&c,entry) || (m==&b && !gsp_native_find(entry)->calls)) return 2;
            if (m==&a && logs[0].size()!=unsigned(tens>9)+unsigned(ones>9)) return 2;
        }
        if (!machine_comparison::same(a,b) || logs[0]!=logs[1] || a.cmos!=b.cmos ||
            !machine_comparison::same(a,direct,256,UINT32_MAX,0) || logs[0]!=logs[2] || a.cmos!=direct.cmos) {
            std::fprintf(stderr,"clock digits %u %u trial %u ST %08x/%08x\n",tens,ones,trial,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
            return 1;
        }
        ++calls; errors+=unsigned(logs[0].size());
    }
    std::printf("%u match clock roster and digit updates matched, including %u image diagnostics at both entries\n",calls,errors);
    return 0;
}

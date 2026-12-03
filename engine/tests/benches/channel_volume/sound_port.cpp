#include "../machine_compare.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Write=std::array<uint32_t,8>;
struct Bus {
    machine::Machine *machine;
    bool redirect;
    std::vector<Write> writes;
};
void capture(void *user,int byte)
{
    auto &bus=*static_cast<Bus *>(user);
    auto &m=*bus.machine; auto &c=m.cpu;
    bus.writes.push_back({uint32_t(byte),c.r[SP],gsp_get_st(&c),c.r[A0],c.r[A1],c.r[A2],c.r[A3],c.r[A4]});
    if (bus.redirect && bus.writes.size()==1) wr_long(&c,m.symbol("_sound_addr"),m.symbol("ram_lst"));
}
}

int check_sound_port()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases=0, bytes=0, timeouts=0;
    for (auto command : {0u,1u,0x80u,0x1255u,0xffaau,0x10010u,0x7fffffffu,0x80000000u,~0u})
        for (unsigned board=0; board<4; ++board) for (unsigned flags=0; flags<8; ++flags) {
            Bus buses[]={{&a,bool(flags&4),{}},{&b,bool(flags&4),{}}};
            for (auto &bus : buses) {
                auto &m=*bus.machine; auto &c=m.cpu; auto sym=[&](const char *s){return m.symbol(s);};
                gsp_native_clear(); gsp_ram=m.ram.data();
                gsp_set_st(&c,(flags&1 ? 0xf0000030u : 0x28u));
                for (unsigned i=0; i<32; ++i) c.r[i]=0x2a70f03cu+i;
                c.r[A3]=command; c.r[SP]=eq::sys::STCKST;
                constexpr uint32_t stack_seed = 0xa5538200u;
                for (unsigned i = 0; i < 5; ++i)
                    wr_long(&c, eq::sys::STCKST - (i + 2) * 32, stack_seed + i);
                const unsigned seed=7+board;
                m.hcount_seed=seed;
                m.user=&bus; m.sound_byte=capture;
                wr_word(&c,sym("SOUNDSUP"),flags&2 ? ~0u : 0);
                wr_long(&c,sym("_sound_addr"),eq::sys::SOUND);
                // The high byte of HCOUNT never sets its sign bit. Every read advances its seed,
                // so this fixture also counts every read in both 130-iteration timeouts.
                const auto status=board==0 ? eq::sys::SOUNDIRQ : board==1 ? eq::gsp::HCOUNT-4 :
                                  board==2 ? eq::gsp::HCOUNT+4 : sym("ram_lst")+32;
                wr_long(&c,sym("_soundirq_addr"),status);
                wr_word(&c,sym("ram_lst"),0xba55);
                wr_long(&c,sym("ram_lst")+32,0xffff);
                if (&m==&b && !register_sound_port(sym,error)) return 2;
                const auto entry=sym("SNDSND");
                if (!call(&c,entry) || (&m==&b && !gsp_native_find(entry)->calls)) return 2;
                for (unsigned i = 0; i < 5; ++i) {
                    const auto expected = &m == &a ? c.r[A0 + i] : stack_seed + i;
                    if (rd_long(&c, eq::sys::STCKST - (i + 2) * 32) != expected) return 1;
                }
                if (&m==&a) {
                    const bool sends=!(flags&2) && command<0x80000000u;
                    if (bus.writes.size()!=(sends ? bus.redirect ? 1u : 2u : 0u)) return 2;
                    if (board==2 && sends) {
                        auto after=seed;
                        for (unsigned i=0; i<260; ++i) after=after*1103515245u+12345u;
                        if (after!=m.hcount_seed) return 2;
                        timeouts+=2;
                    }
                }
            }
            if (!machine_comparison::same(a,b) || buses[0].writes!=buses[1].writes || a.snd_count!=b.snd_count ||
                a.snd_have_high!=b.snd_have_high || a.snd_high!=b.snd_high ||
                !std::equal(std::begin(a.snd_queue),std::end(a.snd_queue),std::begin(b.snd_queue))) {
                std::fprintf(stderr,"sound port command %08x board %u flags %u bytes %zu/%zu\n",command,board,flags,
                             buses[0].writes.size(),buses[1].writes.size()); return 1;
            }
            ++cases; bytes+=unsigned(buses[0].writes.size());
        }
    std::printf("%u sound port calls matched across %u writes and %u readiness timeouts\n",cases,bytes,timeouts);
    return 0;
}

#include "../machine_compare.h"
#include "game/holds.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace P=eq::plyr;
}
int check_buttons()
{
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) ||
        !direct.init("../../xlat",error) || !a.load_state("ladder.state") || !b.load_state("ladder.state") ||
        !direct.load_state("ladder.state")) return 2;
    const auto baseline=a.ram;
    using Buttons=std::array<unsigned,3>;
    const Buttons inputs[]={{0,0,0},{16,0,1},{17,0,1},{18,0,0},{0,18,0},{0,0,18},{7,5,5},
                            {7,5,6},{7,5,7},{0xffff,19,0},{0x8000,0,18},{0x7fff,0x7fff,0x7fff}};
    unsigned cases=0, reversals=0, sound_bytes=0;
    for (auto buttons : inputs) for (unsigned variant=0; variant<16; ++variant)
        for (unsigned channel=0; channel<=4; ++channel) {
            std::vector<int> audio[3];
            int sum=0;
            for (auto button : buttons) sum+=variant&1 ? static_cast<int16_t>(button) : int(button);
            // Both answers of the flow's branch: a reversal happens, or the presses are not enough.
            const bool expected=sum>=18 && !(variant&4);
            for (auto *m : {&a,&b,&direct}) {
                m->ram=baseline; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
                gsp_set_st(&c,variant&1 ? 0xf0000030 : 0x10);
                for (unsigned i=0;i<32;++i) c.r[i]=0x91124700+i;
                const auto wrestler=sym("SPRCSTR")+(variant&2 ? 0 : eq::mproc::SPRCSIZ);
                const auto attacker=wrestler+eq::mproc::SPRCSIZ;
                c.r[SP]=eq::sys::STCKST; c.r[A13]=wrestler;
                wr_word(&c,wrestler+P::SPUNCHB_COUNT,buttons[0]);
                wr_word(&c,wrestler+P::SKICKB_COUNT,buttons[1]);
                wr_word(&c,wrestler+P::BLOCKB_COUNT,buttons[2]);
                wr_word(&c,wrestler+P::IMMOBILIZE_TIME,variant&4);
                wr_word(&c,wrestler+P::STATUS_FLAGS,variant&8 ? 0x81a3 : 0x1010);
                wr_long(&c,wrestler+P::WHOHITME,attacker);
                wr_long(&c,wrestler+P::SMART_TARGET,0);
                wr_word(&c,attacker+P::IMMOBILIZE_TIME,0);
                wr_word(&c,sym("ENDLESS_SOUND"),channel);
                m->user=&audio[m==&a ? 0 : m==&b ? 1 : 2];
                m->sound_byte=[](void *u,int v){static_cast<std::vector<int>*>(u)->push_back(v);};
                const auto entry=sym("bozo_check");
                if (m!=&a && !register_hold_reversal(sym,error)) return 2;
                if (m==&direct) {
                    constexpr uint32_t marker=0x7123abcd;
                    const auto slot=c.r[SP]-32;
                    wr_long(&c,slot,marker);
                    c.trace=nullptr; // This fixture resumes after boot, without the Machine's intro hook.
                    c.running_slice=GSP_DIRECT_TASK;
                    bool reversed=false;
                    const bool ok=check_move_hold_reversal(&c,reversed);
                    if (!ok || rd_long(&c,slot)!=marker || reversed!=expected) {
                        std::fprintf(stderr,"direct reversal %u/%u/%u mode %u channel %u returned %d, reversed %d, "
                                     "expected %d, slot %08x\n",
                                     buttons[0],buttons[1],buttons[2],variant,channel,ok,reversed,expected,
                                     rd_long(&c,slot));
                        return 1;
                    }
                } else if (!call(&c,entry)) return m==&a ? 2 : 1;
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a) {
                    if (bool(c.c)!=expected || (rd_long(&c,wrestler+P::SMART_TARGET)==attacker)!=expected ||
                        (rd_word(&c,attacker+P::IMMOBILIZE_TIME)==32)!=expected) return 2;
                    reversals+=expected;
                }
            }
            if (!machine_comparison::same(a,b) || !machine_comparison::same(a,direct) ||
                audio[0]!=audio[1] || audio[0]!=audio[2]) {
                std::fprintf(stderr,"reversal %u/%u/%u mode %u channel %u flags %08x/%08x sound %zu/%zu\n",
                             buttons[0],buttons[1],buttons[2],variant,channel,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),
                             audio[0].size(),audio[1].size()); return 1;
            }
            sound_bytes+=unsigned(audio[0].size()); ++cases;
        }
    std::printf("%u holds matched on both entries, %u reversals and %u DCS bytes\n",cases,reversals,sound_bytes);
    return reversals && sound_bytes ? 0 : 2;
}

#include "../machine_compare.h"
#include "game/life_data_state.h"
#include "xlat/eq.h"

int check_comeback()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace L = eq::lifebar_asm;
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error)) return 2;
    unsigned cases = 0, direct_cases = 0;
    constexpr unsigned boundary = L::LIFE_MAX*80/100;
    for (unsigned player : {0u,1u,2u,5u}) for (unsigned pos = 0; pos < eq::game::NUM_WRES; ++pos)
        for (unsigned health : {0u,boundary-1,boundary,boundary+1,0xffffu}) for (unsigned layout = 0; layout < 9; ++layout) {
            const bool narrow = layout == 8; // The empty roster isolates the award and its two saved locals.
            for (auto *m : {&a,&b,&direct}) {
                if (m == &direct && narrow) continue;
                auto sym = [&](const char *n){return m->symbol(n);};
                gsp_native_clear(); game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                gsp_set_st(&c, 0xf0000030);
                c.fs[1] = narrow ? 16 : 32;
                for (int i = 0; i < 32; ++i) c.r[i] = 0xa34d0000 + i;
                c.r[SP] = eq::sys::STCKST; c.r[A10] = player;
                constexpr uint32_t marker = 0x5a763871;
                wr_long(&c, c.r[SP] - 64, marker);
                wr_long(&c, c.r[SP] - 96, marker);
                for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) {
                    const auto w = sym("SPRCSTR") + i * eq::mproc::SPRCSIZ;
                    const auto number = (i+1) % eq::game::NUM_WRES;
                    const bool active = (layout & 4) || (i == pos && (layout & 2));
                    wr_long(&c,sym("process_ptrs") + 32*i,active ? w : 0);
                    wr_word(&c,w+P::PLYR_SIDE,i == pos && (layout & 1) ? player : player ^ 1);
                    wr_word(&c,w+P::PLYRNUM,number);
                    wr_word(&c,sym("life_data") + number * L::PLT_SIZE + L::PLT_LIFE,i == pos ? health : L::LIFE_MAX);
                }
                wr_long(&c,sym("pcomeback"),0x45113783);
                wr_long(&c,sym("pcomeback")+32,0x794113ad);
                if (m == &direct) {
                    life_data_state::qualify_comeback(&c,player);
                    if (rd_long(&c,c.r[SP]-64) != marker || rd_long(&c,c.r[SP]-96) != marker) return 1;
                    continue;
                }
                if (m == &b && !register_life_data(sym,error)) return 2;
                const auto entry = sym("arm_comeback_award");
                if (!call(&c,entry)) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
                if (m == &b && !narrow &&
                    (rd_long(&c, c.r[SP] - 64) != marker || rd_long(&c, c.r[SP] - 96) != marker)) {
                    std::fprintf(stderr, "comeback check wrote into the caller's unused stack\n");
                    return 1;
                }
            }
            if (!machine_comparison::same(a,b) ||
                (!narrow && !machine_comparison::same(a,direct,256,UINT32_MAX,0))) {
                std::fprintf(stderr,"comeback player %u pos %u health %x layout %u ST %08x/%08x\n",player,pos,health,
                             layout,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            ++cases;
            if (!narrow) ++direct_cases;
        }
    std::printf("%u comeback eligibility checks matched, including %u direct calls\n",cases,direct_cases);
    return 0;
}

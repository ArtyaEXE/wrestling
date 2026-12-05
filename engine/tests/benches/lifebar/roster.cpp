#include "../machine_compare.h"
#include "game/life_data_state.h"
#include "xlat/eq.h"
#include <string_view>

int check_roster()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace L = eq::lifebar_asm;
    machine::Machine a, b, direct;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) || !direct.init("../../xlat", error)) return 2;
    unsigned cases = 0;
    for (const char *name : {"anyone_bucking","set_all_buckoffs","is_perfect"})
        for (unsigned position : {0u, 3u, 6u, 7u})
            for (unsigned flags = 0; flags < 8; ++flags)
                for (unsigned option = 0; option < 16; ++option) {
                    for (auto *m : {&a,&b,&direct}) {
                        gsp_native_clear();
                        game_ram_bytes = m->ram.data();
                        auto &c = m->cpu;
                        auto sym = [&](const char *n) { return m->symbol(n); };
                        gsp_set_st(&c, option & 1 ? 0xf0000030 : 0x30);
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x13570000u + i;
                        c.r[SP] = eq::sys::STCKST;
                        const auto first = sym("SPRCSTR"), roster = sym("process_ptrs"), table = sym("life_data");
                        wr_word(&c, sym("royal_rumble"), option & 1);
                        wr_word(&c, sym("belt_type"), option & 2);
                        wr_long(&c, sym("CURRENT_LADDER"), sym("LADDER") + 32 * (eq::progress_asm::FINAL_BATTLE - 1));
                        c.r[A10] = first;
                        for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) {
                            const auto w = first + i * eq::mproc::SPRCSIZ;
                            const bool extra = (option & 4) && i != 2;
                            wr_long(&c,roster + i * 32, i == position || extra ? w : 0);
                            const auto status = i != position ? P::M_DO_BUCKOFF | P::M_DID_BUCKOFF :
                                ((flags & 1 ? P::M_DO_BUCKOFF : 0) | (flags & 2 ? P::M_NEW_BUCKOFF : 0) |
                                 (flags & 4 ? P::M_DID_BUCKOFF : 0));
                            wr_long(&c,w + P::STATUS_FLAGS, status | (option & 8 ? 0x80108000 : 0x11));
                            wr_word(&c,w + P::PLYRNUM, i);
                            wr_word(&c,w + P::PLYR_SIDE, i && (option & 8) ? 1 : 0);
                            wr_word(&c,table + i * L::PLT_SIZE + L::PLT_LIFE, i == position && (flags & 1) ? 162 : 163);
                        }
                        if (m == &direct) {
                            const auto status = gsp_get_st(&c);
                            uint32_t registers[32];
                            std::copy_n(c.r,32,registers);
                            const std::string_view query(name);
                            if (query == "anyone_bucking") {
                                if (life_data_state::find_buckoff(&c) != a.cpu.r[A0]) return 1;
                            } else if (query == "is_perfect") {
                                if (life_data_state::unwounded_team(&c,first) != bool(a.cpu.c)) return 1;
                            } else {
                                life_data_state::block_buckoffs(&c);
                            }
                            if (gsp_get_st(&c) != status || !std::equal(registers,registers+32,c.r)) return 1;
                            continue;
                        }
                        if (m == &b && !register_life_data(sym,error)) return 2;
                        const auto entry = sym(name);
                        if (!call(&c,entry)) return m == &a ? 2 : 1;
                        if (m == &b && !gsp_native_find(entry)->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b) || !machine_comparison::same(a,direct,256,UINT32_MAX,0)) {
                        std::fprintf(stderr,"%s slot %u flags %x option %u ST %08x/%08x\n",name,position,flags,option,
                                     gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                        return 1;
                    }
                    ++cases;
                }
    std::printf("%u buckoff and perfect-match roster cases matched through address and direct C++ entries\n",cases);
    return 0;
}

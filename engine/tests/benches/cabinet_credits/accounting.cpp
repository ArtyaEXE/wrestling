#include "../machine_compare.h"
#include "../cmos_fixture.h"
#include "game/cmos.h"
#include <array>
#include <string_view>

namespace {
using namespace wwf;
using namespace game;
namespace L = eq::link;
}

int check_accounting()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases = 0, cleared = 0, denied = 0, admitted = 0;
    const std::array<std::string_view,14> routines{
        "SET_PAGE","DEF_PAGE","COIN_PAG","ADJ_PAGE","ADJPOINT","GET_ADJ","PUT_ADJ",
        "FORM_COIN_CKSUM","FORM_COIN_CKSUM_AND_STORE","CCCC","GET_CREDITS","CR_STRTP","CR_CONTP","CRED_P"
    };
    for (auto routine : routines) for (uint32_t price : {0u,1u,3u,0xffu,0x80000001u})
        for (unsigned coins : {0u,1u,2u,3u,0xffu}) for (unsigned mode = 0; mode < 8; ++mode) {
            for (auto *m : {&a,&b}) {
                auto &c = m->cpu; gsp_native_clear(); game_ram_bytes = m->ram.data();
                auto sym = [&](const char *n){ return m->symbol(n); };
                gsp_set_st(&c, mode & 1 ? 0xf0000030 : 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x03ade400 + i;
                c.r[SP] = eq::sys::STCKST;
                c.r[A0] = mode & 4 ? eq::audit::ADJFREPL : eq::audit::ADJCSTRT;
                c.r[A1] = mode & 2 ? 0x812345ef : coins;
                cabinet_fixture::adjustment(&c,eq::audit::ADJFREPL, mode & 2 ? (mode & 4 ? 0xffffffff : 1) : 0);
                cabinet_fixture::adjustment(&c,eq::audit::ADJCSTRT,price);
                cabinet_fixture::adjustment(&c,eq::audit::ADJCCONT,price + 1);
                uint32_t sum = 0;
                for (unsigned i = 0; i < L::COIN_CKSUM_BYTES; ++i) {
                    const auto v = i ? (price + i*37 + mode*11) & 255 : coins;
                    wr_word(&c,L::COIN_CKSUM_START + i*L::C_BYTE_SIZE, 0x5100 | v);
                    sum += v;
                }
                gsp_wr(&c,L::COIN_CKSUM,8,(~sum ^ (mode & 1)) & 255);
                // Exercise both the cold-start direct call and the hook used by translated callers.
                if (m == &b && routine == "CRED_P" && price == 0) {
                    if (!call_cpp<checked_credits>(&c)) return 1;
                } else {
                    if (m == &b && !register_cabinet_credits(sym,error)) return 2;
                    const auto entry = sym(routine.data());
                    if (!call(&c,entry)) return m == &a ? 2 : 1;
                    if (m == &b && !gsp_native_find(entry)->calls) return 2;
                }
                if (m == &a && routine == "CCCC" && (mode & 1)) {
                    if (gsp_rd(&c,L::CREDITS,8) || gsp_rd(&c,L::COIN_CKSUM,8) != 255) return 2;
                    ++cleared;
                }
                if (routine == "CRED_P") {
                    const unsigned balance = mode & 1 ? 0 : coins;
                    if (c.r[A0] != balance || bool(c.z) != (balance == 0 && !(mode & 2))) {
                        std::fprintf(stderr,"CRED_P balance %u mode %u returned %u Z=%d\n",coins,mode,c.r[A0],int(c.z));
                        return 1;
                    }
                }
                if (m == &a && (routine == "CR_STRTP" || routine == "CR_CONTP")) {
                    if (c.c) ++denied; else ++admitted;
                }
            }
            if (!machine_comparison::same(a,b) || a.cmos != b.cmos) {
                std::fprintf(stderr,"%s price %08x coins %u mode %u ST %08x/%08x\n",
                             routine.data(),price,coins,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
            }
            ++cases;
        }
    std::printf("%u cabinet accounting cases matched, %u checksum repairs and %u/%u admitted/denied starts or continues\n",
                cases,cleared,admitted,denied);
    return cleared && admitted && denied ? 0 : 2;
}

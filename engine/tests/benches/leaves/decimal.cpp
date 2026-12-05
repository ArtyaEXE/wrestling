#include "../machine_compare.h"
#include "game/decimal.h"
#include "xlat/eq.h"
#include <vector>

int check_decimal()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    std::vector<uint32_t> values{0,1,9,10,15,16,99,100,101,999,1000,1001,99999998,99999999,100000000,
                                 0x10000000,0x99999999,0x12345678,0xfedcba98,0xffffffff,0x80000000};
    for (uint32_t digit=0; digit<16; ++digit) for (unsigned place=0; place<8; ++place)
        values.push_back(digit << (place*4));
    unsigned calls=0;
    for (auto name : {"BINBCD","BCDBIN"}) for (auto value : values)
        for (unsigned field : {1u,3u,4u,8u,16u,32u}) for (bool carry : {false,true}) {
            for (auto *m : {&a,&b}) {
                auto sym=[&](const char *n){return m->symbol(n);};
                gsp_native_clear(); game_ram_bytes=m->ram.data(); auto &c=m->cpu;
                gsp_set_st(&c,(carry ? 0xf0000030u : 0x30u) | ((field&31)<<6));
                for (unsigned i=0; i<32; ++i) c.r[i]=0x40512222+i;
                c.r[SP]=eq::sys::STCKST; c.r[A0]=value;
                if (m==&b && !register_decimal(sym,error)) return 2;
                const auto entry=sym(name);
                if (!call(&c,entry)) return m==&a ? 2 : 1;
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"%s value %08x field %u carry %d ST %08x/%08x\n",name,value,field,carry,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
            }
            ++calls;
        }
    std::printf("%u packed decimal conversions matched\n",calls);
    return 0;
}

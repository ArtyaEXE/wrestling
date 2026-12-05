#include "../machine_compare.h"
#include "game/cmos.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Bus = std::array<uint32_t, 2>;
struct Observation {
    gsp_t *cpu;
    std::vector<Bus> writes;
};
void observe_byte(void *user, int value)
{
    auto &log = *static_cast<Observation *>(user);
    log.writes.push_back({static_cast<uint32_t>(value), rd_long(log.cpu, eq::sys::CMOSWE)});
}
}

int check_values()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases = 0, observed_bytes = 0;
    for (auto name : {"RC_BYTE","RC_BYTEI","RC_WORD","RC_WORDI","RC_LONG","RC_LONGI",
                      "WC_BYTE","WC_BYTEI","WC_WORD","WC_WORDI","WC_LONG","WC_LONGI"})
        for (uint32_t address : {machine::kCmosBase, machine::kCmosBase + 0x79du, eq::sys::CMOSWE - 16,
                                 machine::kRamBase + 0x4200u, 0xffffffe0u, 0xfffffff0u, machine::kSound,
                                 machine::kSound - 16, machine::kSound - 32, machine::kSound - 48})
            for (uint32_t value : {0u, 0xffu, 0x81542367u, 0xffff0000u})
                for (unsigned mode = 0; mode < 4; ++mode) {
                    Observation logs[2]{{&a.cpu,{}},{&b.cpu,{}}};
                    uint64_t elapsed[2];
                    for (auto *m : {&a,&b}) {
                        auto &c = m->cpu; gsp_native_clear(); game_ram_bytes = m->ram.data();
                        auto sym = [&](const char *n){return m->symbol(n);};
                        gsp_set_st(&c, mode & 1 ? 0xf0000030 : 0x30);
                        c.fs[0] = mode & 2 ? 8 : 16;
                        c.fs[1] = mode & 1 ? 16 : 32;
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x31296d50u + i;
                        c.r[A7] = address; c.r[A0] = value; c.r[SP] = eq::sys::STCKST;
                        m->sound_byte = nullptr;
                        for (unsigned i = 0; i < 4; ++i) {
                            auto dest = address + 16*i;
                            if (dest >= machine::kCmosBase && dest < machine::kCmosEnd)
                                gsp_wr(&c, dest, 16, 0x8900u | ((value >> (24-8*i)) & 0xffu));
                            if (dest >= machine::kRamBase && dest < machine::kRamEnd)
                                gsp_wr(&c, dest, 16, 0xc500u | ((value >> (24-8*i)) & 0xffu));
                        }
                        wr_long(&c, eq::sys::CMOSWE, 0xadbc27e3);
                        m->user = &logs[m == &b]; m->sound_byte = observe_byte;
                        if (m == &b && !register_cmos_access(sym,error)) return 2;
                        const auto before = c.executed;
                        if (!call(&c,sym(name))) return m == &a ? 2 : 1;
                        elapsed[m == &b] = c.executed - before;
                        if (m == &b && !gsp_native_find(sym(name))->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b) || a.cmos != b.cmos || a.fb != b.fb ||
                        elapsed[0] != elapsed[1] || logs[0].writes != logs[1].writes) {
                        std::fprintf(stderr,"%s at %08x value %08x mode %u ST %08x/%08x bus %zu/%zu instructions %llu/%llu\n",
                                     name,address,value,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].writes.size(),logs[1].writes.size(),
                                     static_cast<unsigned long long>(elapsed[0]),static_cast<unsigned long long>(elapsed[1]));
                        return 1;
                    }
                    observed_bytes += unsigned(logs[0].writes.size()); ++cases;
                }
    std::printf("%u CMOS accesses matched, %u data bytes sampled with their preceding write enable\n",cases,observed_bytes);
    return observed_bytes ? 0 : 2;
}

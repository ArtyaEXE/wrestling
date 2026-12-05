#include "../machine_compare.h"
#include "game/mproc.h"
#include "xlat/eq.h"

int check_lookup()
{
    using namespace wwf;
    using namespace game;
    namespace M = eq::mproc;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!b.bind_process_pool(error)) return 2;
    unsigned cases = 0;
    for (unsigned length : {0u, 1u, 4u})
        for (unsigned self : {0u, 1u, 2u, 4u})
            for (unsigned id : {0u, 0x10u, 0x12u, 0x8012u, 0x12348012u})
                for (unsigned mask : {0u, 3u, 0xfff0u, ~0u})
                    for (unsigned status : {0x30u, 0xf0000010u}) {
                        for (auto *m : {&a, &b}) {
                            auto &c = m->cpu;
                            auto sym = [&](const char *n) { return m->symbol(n); };
                            gsp_native_clear();
                            game_ram_bytes = m->ram.data();
                            gsp_set_st(&c, status);
                            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12345000u + i * 19;
                            c.r[SP] = eq::sys::STCKST;
                            const auto base = sym("PRCSTR");
                            c.r[A13] = base + self * M::PRCSIZ;
                            auto previous = sym("ACTIVE");
                            const unsigned ids[] = {0x8012, 0x11, 0x12, 0x8012};
                            const unsigned order[] = {2, 3, 0, 1};
                            for (unsigned i = 0; i < length; ++i) {
                                const auto slot = base + order[i] * M::PRCSIZ;
                                wr_long(&c, previous, slot);
                                wr_word(&c, slot + M::PROCID, ids[i]);
                                previous = slot;
                            }
                            wr_long(&c, previous, 0);
                            const auto entry = sym("EXISTP");
                            if (m == &b && !register_process_lifecycle(sym,error)) return 2;
                            if (!call(&c, entry, {{A0,id},{A1,mask}})) return m == &a ? 2 : 1;
                            if (m == &b && !gsp_native_find(entry)->calls) return 2;
                        }
                        if (!machine_comparison::same(a,b)) {
                            std::fprintf(stderr,"EXISTP length %u self %u id %x mask %x flags %08x/%08x\n",
                                         length,self,id,mask,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                            return 1;
                        }
                        ++cases;
                    }
    std::printf("%u masked process queries matched\n",cases);
    return 0;
}

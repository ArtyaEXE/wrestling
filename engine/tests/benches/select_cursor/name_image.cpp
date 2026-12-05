#include "../machine_compare.h"
#include "xlat/eq.h"
#include <vector>

namespace wwf::game {
bool register_select_cursor(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
std::vector<uint32_t> *callers;
int observe(gsp_t *c) { callers->push_back(c->r[A1]); return returns(c); }
}

int check_name_image()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned checks = 0, diagnostics = 0;
    for (unsigned slot = 0; slot < 8; ++slot) for (unsigned width : {16u, 32u})
        for (bool sign : {false, true}) {
            std::vector<uint32_t> logs[2];
            for (auto *m : {&a,&b}) {
                auto &c = m->cpu; gsp_native_clear(); game_ram_bytes = m->ram.data(); gsp_set_st(&c, 0x30);
                auto sym = [&](const char *n){ return m->symbol(n); };
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x83112100 + i;
                c.r[A8] = 0xa41cdcef; c.r[A11] = slot; c.r[A13] = sym("PRCSTR"); c.r[SP] = eq::sys::STCKST;
                c.fs[1] = static_cast<uint8_t>(width); c.fe[1] = sign;
                wr_long(&c, c.r[A13] + 0x140, sym("OBJSTR"));
                wr_long(&c, c.r[SP] + 32, 0x14cba938);
                callers = &logs[m == &b];
                if ((m == &b && !register_select_cursor(sym, error)) ||
                    !gsp_native_register(sym("ERRORLOG"), 1, observe, "name diagnostic")) return 2;
                if (!call(&c, sym("__blk260#update_name"))) return m == &a ? 2 : 1;
            }
            if (!machine_comparison::same(a,b) || a.fb != b.fb || logs[0] != logs[1]) {
                std::fprintf(stderr,"select name slot %u width %u signed %u, diagnostic words %zu/%zu\n",
                             slot,width,sign,logs[0].size(),logs[1].size()); return 1;
            }
            diagnostics += unsigned(logs[0].size()); ++checks;
        }
    std::printf("%u selection name updates with both field widths and %u diagnostics matched\n",checks,diagnostics);
    return diagnostics ? 0 : 2;
}

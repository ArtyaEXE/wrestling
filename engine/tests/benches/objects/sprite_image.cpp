#include "../machine_compare.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Diagnostic = std::array<uint32_t, 3>;
std::vector<Diagnostic> *errors;
int observe(gsp_t *c)
{
    errors->push_back({c->r[A1], c->r[A2], gsp_get_st(c)});
    // Alternate fields may be in effect. Record the actual diagnostic arguments at its public entry.
    return returns(c);
}
}

int check_sprite_image()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!b.bind_object_pool(error)) return 2;
    unsigned cases = 0, diagnostics = 0;
    for (const char *name : {"civani","civanic"})
        for (auto img : {0u, eq::sys::ROM - 1, eq::sys::ROM, a.symbol("SUPER_9"), a.symbol("HITCOMBO2"), a.symbol("SECWND09")})
            for (unsigned control : {0u, 0x001fu, 0xa5c2u, 0xfff0u})
                for (unsigned mode = 0; mode < 8; ++mode) {
                    std::vector<Diagnostic> logs[2];
                    for (auto *m : {&a,&b}) {
                        auto &c = m->cpu; gsp_native_clear(); game_ram_bytes = m->ram.data();
                        auto sym = [&](const char *n){return m->symbol(n);};
                        gsp_set_st(&c, mode & 1 ? 0xf0000030u : 0x30u);
                        c.fs[0] = mode & 2 ? 8 : 16; c.fe[0] = mode & 1;
                        c.fs[1] = mode & 4 ? 16 : 32; c.fe[1] = mode & 1;
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12007a00 + i;
                        c.r[A8] = sym("OBJSTR"); c.r[A0] = img; c.r[A1] = control; c.r[SP] = eq::sys::STCKST;
                        for (unsigned bit = 0; bit < eq::display::OBSIZ; bit += 32)
                            wr_long(&c,c.r[A8] + bit, 0xa5f12780u ^ (control | bit));
                        wr_word(&c,c.r[A8] + eq::display::OCTRL, control ^ 0x56ba);
                        wr_long(&c,c.r[SP],0x1234abbc); wr_long(&c,c.r[SP]+32,0xfef1cb6a);
                        errors = &logs[m == &b];
                        if ((m == &b && !register_object_lists(sym,error)) ||
                            !gsp_native_register(sym("ERRORLOG"),1,observe,"sprite diagnostic")) return 2;
                        if (!call(&c,sym(name))) return m == &a ? 2 : 1;
                        if (m == &b && !gsp_native_find(sym(name))->calls) return 2;
                    }
                    if (!machine_comparison::same(a,b) || logs[0] != logs[1]) {
                        std::fprintf(stderr,"%s image %08x control %04x mode %u ST %08x/%08x errors %zu/%zu\n",
                                     name,img,control,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size());
                        return 1;
                    }
                    if (logs[0].size() != unsigned(img < eq::sys::ROM)) return 2;
                    diagnostics += unsigned(logs[0].size()); ++cases;
                }
    std::printf("%u sprite image changes and %u diagnostic calls matched\n",cases,diagnostics);
    return 0;
}

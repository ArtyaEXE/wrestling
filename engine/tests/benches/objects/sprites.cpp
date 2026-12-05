#include "../palette_fixture.h"
#include "../machine_compare.h"
#include "game/objects.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace D = eq::display;
struct Boundary {
    unsigned calls;
    std::array<uint32_t, 32> regs;
    uint32_t flags;
    bool operator==(const Boundary &rhs) const { return calls == rhs.calls && regs == rhs.regs && flags == rhs.flags; }
};
Boundary palette, error;
void observe(gsp_t *c, Boundary &point)
{
    ++point.calls;
    std::copy_n(c->r, 32, point.regs.begin());
    point.flags = gsp_get_st(c);
}
int log_error(gsp_t *c)
{
    observe(c, error);
    return 0;
}
}

int check_sprites()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string err;
    if (!m.init("../../xlat", err)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto first = sym("OBJSTR"), fresh = first + D::OBSIZ, image = first + 5 * D::OBSIZ;
    const auto sp = eq::sys::STCKST;
    unsigned count = 0;
    for (std::string name : {"GANIOF", "BEGINOBJ", "BEGINOBJP", "BEGINOBJW", "BEGINOBJWP", "BEGINOBJ_TBL", "BEGINOBJW_TBL"})
        for (uint32_t offset : {0xfffdfffbu, eq::sys::IROM - 1u, eq::sys::IROM, 0x00030002u})
            for (unsigned mode = 0; mode < 8; ++mode)
                for (unsigned lists = 0; lists < (name == "GANIOF" ? 1u : 4u); ++lists) {
                    Boundary want{}, want_palette{}, want_error{};
                    std::vector<uint8_t> want_ram;
                    for (bool cpp : {false, true}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0xab);
                        palette_fixture::reset(m);
                        if (cpp && !m.bind_object_pool(err)) return 2;
                        m.user = &c;
                        m.vram_read = [](void *cpu, uint32_t, uint32_t addr, int bits) {
                            if (bits == 16 && (addr == 0x81000 || addr == 0x82000))
                                observe(static_cast<gsp_t *>(cpu), palette);
                        };
                        gsp_native_clear();
                        if ((cpp && !register_object_lists(sym, err)) ||
                            !gsp_native_register(sym("ERRORLOG"), 1, log_error, "sprite error")) return 2;
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12340000u + i * 33;
                        c.r[SP] = sp;
                        gsp_set_st(&c, mode & 1 ? 0xf0000030u : 0x30u);
                        const auto size = (23u << 16) | 17u;
                        wr_long(&c, image, size);
                        wr_long(&c, image + eq::sys::IANIOFF, offset);
                        wr_long(&c, image + eq::sys::ICMAP, 0x81000);
                        c.r[B0] = 0x82000;
                        wr_long(&c, image + eq::sys::ISAG, 0x543210);
                        wr_word(&c, image + eq::sys::ICTRL, mode & 1 ? 0x100 : 0x8100);
                        wr_long(&c, sym("WORLDTLX"), 0x80030006u);
                        wr_long(&c, sym("WORLDTLY"), 0xfffdfffdu);
                        wr_long(&c, sym("OBJLST"), lists & 1 ? first : 0);
                        wr_long(&c, sym("OFREE"), lists & 2 ? fresh : 0);
                        wr_long(&c, first, 0);
                        wr_long(&c, fresh, fresh + D::OBSIZ);
                        c.r[A1] = name == "GANIOF" ? image : 0x80010002u;
                        c.r[A2] = name == "GANIOF" ? size : image;
                        c.r[A4] = 0x82c3u | (mode & 1 ? D::M_FLIPH : 0) | (mode & 2 ? D::M_FLIPV : 0) |
                                  (mode & 4 ? D::M_3D : 0);
                        if (name.find("_TBL") != std::string::npos) {
                            const auto row = first + 7 * D::OBSIZ;
                            wr_word(&c, row, 0x8043);
                            wr_word(&c, row + 16, 0xffef);
                            wr_word(&c, row + 32, 0xf123);
                            wr_long(&c, row + 48, image);
                            wr_word(&c, row + 80, c.r[A4]);
                            wr_word(&c, row + 96, 0xff99);
                            wr_long(&c, row + 112, 0xff00beef);
                            wr_long(&c, row + 144, 0x00036001);
                            c.r[A0] = row;
                        }
                        palette = {};
                        error = {};
                        if (!gsp_call(&c, sym(name.c_str()))) return 2;
                        if (cpp && !gsp_native_find(sym(name.c_str()))->calls) return 2;
                        Boundary got{};
                        observe(&c, got);
                        // Drop only discarded call/save slots below the returned stack pointer.
                        auto end = m.ram.begin() + (sp - machine::kRamBase) / 8;
                        std::fill(end - 128, end, 0);
                        if (palette.calls != unsigned(name != "GANIOF")) return cpp ? 1 : 2;
                        if (!cpp) {
                            want = got;
                            want_palette = palette;
                            want_error = error;
                            want_ram = m.ram;
                        } else if (!(want == got && want_palette == palette && want_error == error && machine_comparison::same_ram(want_ram, m))) {
                            std::fprintf(stderr, "%s offset=%x mode=%u lists=%u final=%d palette=%d error=%d RAM=%d flags=%x/%x\n",
                                name.c_str(),offset,mode,lists,want==got,want_palette==palette,want_error==error,machine_comparison::same_ram(want_ram,m),got.flags,want.flags);
                            for (unsigned i = 0; i < 32; ++i)
                                if (want.regs[i] != got.regs[i] || want_error.regs[i] != error.regs[i])
                                    std::fprintf(stderr, "r%u %x/%x at error %x/%x\n", i,got.regs[i],want.regs[i],error.regs[i],want_error.regs[i]);
                            return 1;
                        }
                    }
                    ++count;
                }
    std::printf("%u image offsets and sprite constructions match RAM, registers, palette and error boundaries\n", count);
    return 0;
}

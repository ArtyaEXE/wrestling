#include "../machine_compare.h"
#include "game/game.h"
#include "xlat/eq.h"

// The attachment leaves against the translated routines: keep_attached (the held one placed at the holder's offsets,
// mirrored by his facing) and master_keep_attached (the same, and the holder lifted to the held one's floor unless he
// is off the ground or a ghost). The partner links, the offsets and the X=0 boundary are compared with all registers
// and flags.
namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

int check_attach()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto blank = original.ram;
    const auto held = original.symbol("SPRCSTR");
    const auto holder = held + eq::mproc::SPRCSIZ;
    unsigned cases = 0;

    for (const char *entry : {"keep_attached", "master_keep_attached"})
        for (unsigned links : {0u, 1u, 2u, 3u})            // 0: both links; 1: held none; 2: holder none; 3: no partner
            for (uint32_t x : {0u, 1u, 0x100u, 0xFFFF0000u})
                for (uint32_t y : {0u, 0x3Eu << 16, 0x100u})
                    for (uint32_t z : {0u, 0x200u, 0xFFFF0000u})
                        for (uint32_t offset : {0u, 0x10000u, 0xFFFF0000u})
                            for (uint32_t facing : {0x08u, 0x00u})
                                for (uint32_t animode : {0u, 0x800u})
                                    for (uint32_t held_y : {0u, 0x20u << 16, 0x2Fu << 16, 0xFFFF0000u}) {
                                    for (auto *m : {&original, &port}) {
                                        m->ram = blank;
                                        game_ram_bytes = m->ram.data();
                                        gsp_native_clear();
                                        auto &c = m->cpu;
                                        auto sym = [&](const char *name) { return m->symbol(name); };
                                        for (auto &r : c.r) r = 0;
                                        gsp_set_st(&c, 0x30);
                                        c.r[SP] = eq::sys::STCKST;
                                        c.r[A13] = entry[0] == 'k' ? held : holder;
                                        if (links != 2) wr_long(&c, held + P::ATTACH_PROC, holder);
                                        if (links != 1 && links != 3) wr_long(&c, holder + P::ATTACH_PROC, held);
                                        if (links == 1) wr_long(&c, held + P::ATTACH_PROC, 0);
                                        if (links == 2) wr_long(&c, holder + P::ATTACH_PROC, 0);
                                        if (links == 3) wr_long(&c, held + P::ATTACH_PROC, 0);
                                        wr_long(&c, holder + P::OBJ_XPOS, x);
                                        wr_long(&c, holder + P::OBJ_YPOS, y);
                                        wr_long(&c, holder + P::OBJ_ZPOS, z);
                                        wr_word(&c, holder + P::ATTACH_XOFF, offset >> 16);
                                        wr_word(&c, holder + P::ATTACH_YOFF, offset >> 16);
                                        wr_word(&c, holder + P::ATTACH_ZOFF, offset >> 16);
                                        wr_word(&c, holder + P::FACING_DIR, facing);
                                        wr_long(&c, held + P::OBJ_XPOS, 0x11111111u);
                                        wr_long(&c, held + P::OBJ_YPOS, held_y);
                                        wr_long(&c, held + P::OBJ_ZPOS, 0x33333333u);
                                        wr_word(&c, held + P::GROUND_Y, 0x20u);
                                        wr_word(&c, held + P::ANIMODE, animode);
                                        if (m == &port && !register_wrestle_leaves(sym, error)) {
                                            std::fprintf(stderr, "%s\n", error.c_str());
                                            return 2;
                                        }
                                        const auto address = sym(entry);
                                        if (!address || !call(&c, address)) return m == &port ? 1 : 2;
                                        if (m == &port && !gsp_native_find(address)->calls) return 2;
                                    }
                                    if (!machine_comparison::same(original, port)) {
                                        std::fprintf(stderr,
                                                     "%s links %u x %08x y %08x z %08x off %08x facing %02x animode "
                                                     "%03x held y %08x: ST %08x/%08x\n", entry, links, x, y, z, offset,
                                                     facing, animode, held_y, gsp_get_st(&original.cpu),
                                                     gsp_get_st(&port.cpu));
                                        return 1;
                                    }
                                    ++cases;
                                }
    std::printf("%u attachment cases matched (both links, held and holder, mirrored X, the zero X, lifted, ghost)\n",
                cases);
    return 0;
}

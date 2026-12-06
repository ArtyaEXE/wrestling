#include "../machine_compare.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <functional>

// The toss and facing checks against the translated code: free_toss_check (the depth separation and the block button),
// fix_bnc_flip (Doink's bounce facing at the ring centre) and drone_change_back (the human control restored for the
// first two roster slots). Every register and flag is compared.
namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

int check_toss_facing()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace R = eq::ring;
    namespace D = eq::display;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto blank = original.ram;
    const auto fighter = original.symbol("SPRCSTR");
    const auto other = fighter + eq::mproc::SPRCSIZ;
    unsigned cases = 0;

    auto run = [&](const char *entry, const std::function<void(machine::Machine &)> &seed) -> int {
        for (auto *m : {&original, &port}) {
            m->ram = blank;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            auto &c = m->cpu;
            for (auto &r : c.r) r = 0;
            gsp_set_st(&c, 0x30);
            c.r[SP] = eq::sys::STCKST;
            c.r[A13] = fighter;
            seed(*m);
            auto sym = [&](const char *name) { return m->symbol(name); };
            if (m == &port && !register_anim(sym, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                return 2;
            }
            const auto address = sym(entry);
            if (!address || !call(&c, address)) return m == &port ? 1 : 2;
            if (m == &port && (!gsp_native_find(address) || !gsp_native_find(address)->calls)) return 2;
        }
        if (!machine_comparison::same(original, port)) {
            std::fprintf(stderr, "%s: ST %08x/%08x\n", entry, gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
            return 1;
        }
        ++cases;
        return 0;
    };

    for (uint32_t delta : {0u, 14u << 16, 15u << 16, 16u << 16, 0u - (16u << 16), 0x80000000u})
        for (uint32_t buttons : {0u, eq::game::PLAYER_BLOCK_VAL})
            for (uint32_t mode : {0u, eq::anim::MODE_STATUS, 0x1234u}) {
                const auto result = run("free_toss_check", [&](machine::Machine &m) {
                    auto &c = m.cpu;
                    wr_word(&c, fighter + P::CLOSEST_NUM, 0);
                    wr_word(&c, fighter + P::OBJ_ZPOSINT, 0x100);
                    wr_long(&c, fighter + P::OBJ_ZPOS, 0x1000000u);
                    wr_long(&c, other + P::OBJ_ZPOS, 0x1000000u + delta);
                    wr_word(&c, fighter + P::BUT_VAL_CUR, buttons);
                    wr_word(&c, fighter + P::ANIMODE, mode);
                    wr_long(&c, m.symbol("process_ptrs"), other);
                });
                if (result) return result;
            }

    for (uint32_t x : {R::RING_X_CENTER - 1, R::RING_X_CENTER, R::RING_X_CENTER + 1, 0u, 0x7FFFu})
        for (uint32_t control : {0u, D::M_FLIPH, 0x20u, 0xFFFFFFFFu}) {
            const auto result = run("fix_bnc_flip", [&](machine::Machine &m) {
                auto &c = m.cpu;
                wr_word(&c, fighter + P::OBJ_XPOSINT, x);
                wr_word(&c, fighter + P::OBJ_CONTROL, control);
            });
            if (result) return result;
        }

    for (uint32_t roster : {0u, 1u, 2u, 3u, 0xFFFFu})
        for (uint32_t type : {0u, 1u, 2u}) {
            const auto result = run("drone_change_back", [&](machine::Machine &m) {
                auto &c = m.cpu;
                wr_word(&c, fighter + P::PLYRNUM, roster);
                wr_word(&c, fighter + P::PLYR_TYPE, type);
            });
            if (result) return result;
        }

    std::printf("%u toss and facing cases matched (depth around 15, block held and not, both sides of the centre, "
                "the first two roster slots)\n", cases);
    return 0;
}

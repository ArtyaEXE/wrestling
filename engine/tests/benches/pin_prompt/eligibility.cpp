#include "../machine_compare.h"
#include "xlat/eq.h"

int check_eligibility()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace M = eq::mproc;
    machine::Machine reference, native;
    std::string error;
    if (!reference.init("../../xlat", error) || !native.init("../../xlat", error)) return 2;
    const auto lookup = [&](const char *name) { return native.symbol(name); };
    const Symbols symbols{lookup, error};
    bind_pins(symbols);
    bind_process_ptrs(symbols);
    if (!error.empty()) return 2;

    enum class Roster { clear, teammate, standing, zombie, missing_pin_flag };
    unsigned cases = 0, pinned = 0;
    for (unsigned side : {0u, 1u})
        for (auto roster : {Roster::clear, Roster::teammate, Roster::standing, Roster::zombie, Roster::missing_pin_flag})
            for (unsigned x : {0x6fu, 0x70u, 0x71u}) for (unsigned z : {0x4fu, 0x50u, 0x51u}) {
                const auto first = reference.symbol("SPRCSTR");
                const auto fighter = first + side * M::SPRCSIZ;
                const auto victim = first + (1 - side) * M::SPRCSIZ;
                const auto other = first + (eq::game::NUM_WRES - 1) * M::SPRCSIZ;
                const auto caller = first + 2 * M::SPRCSIZ;
                const bool eligible = roster != Roster::standing && roster != Roster::zombie &&
                    roster != Roster::missing_pin_flag && x <= 0x70 && z <= 0x50;
                for (auto *m : {&reference, &native}) {
                    auto &c = m->cpu;
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    std::fill(m->ram.begin(), m->ram.end(), 0);
                    gsp_set_st(&c, 0xf0000030);
                    for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = 0x83a10000u + reg * 31;
                    c.r[SP] = eq::sys::STCKST;
                    const auto table = m->symbol("process_ptrs");
                    wr_long(&c, table + side * 32, fighter);
                    wr_long(&c, table + (1 - side) * 32, victim);
                    wr_word(&c, fighter + P::PLYR_SIDE, side);
                    wr_word(&c, fighter + P::CLOSEST_NUM, 1 - side);
                    wr_word(&c, fighter + P::CLOSEST_DIST, x);
                    wr_word(&c, fighter + P::CLOSEST_ZDIST, z);
                    wr_word(&c, victim + P::PLYR_SIDE, 1 - side);
                    wr_word(&c, victim + P::PLYRMODE, P::MODE_DEAD);
                    wr_word(&c, victim + P::STATUS_FLAGS,
                            P::M_KOD | (roster == Roster::missing_pin_flag ? 0 : 1u << P::B_PINABLE));
                    wr_word(&c, victim + M::PTIME, 9);
                    for (auto field : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL}) wr_long(&c, victim + field, 0xf0123456);
                    if (roster == Roster::teammate || roster == Roster::standing || roster == Roster::zombie) {
                        wr_long(&c, table + (eq::game::NUM_WRES - 1) * 32, other);
                        wr_word(&c, other + P::PLYR_SIDE, roster == Roster::teammate ? side : 1 - side);
                        wr_word(&c, other + P::PLYRMODE, roster == Roster::zombie ? P::MODE_DEAD : P::MODE_NORMAL);
                        if (roster == Roster::zombie) wr_word(&c, other + P::STATUS_FLAGS, 1u << P::B_ZOMBIE);
                    }
                    if (m == &reference) {
                        c.r[A13] = fighter;
                        if (!gsp_call(&c, m->symbol("can_pin"))) return 2;
                        c.r[A13] = caller;
                    } else {
                        c.r[A13] = caller;
                        if (try_queue_pin(&c, fighter) != eligible || c.r[A13] != caller) return 1;
                    }
                    if (bool(c.c) != eligible || (rd_long(&c, victim + P::WHOPINNEDME) == fighter) != eligible ||
                        rd_word(&c, victim + M::PTIME) != (eligible ? 1u : 9u)) return m == &reference ? 2 : 1;
                }
                if (!machine_comparison::same(reference, native)) {
                    std::fprintf(stderr, "pin differs for side %u roster %u distances %x/%x\n", side, unsigned(roster), x, z);
                    return 1;
                }
                ++cases;
                pinned += eligible;
            }
    std::printf("%u pin eligibility cases matched, %u accepted on their original wake\n", cases, pinned);
    return pinned ? 0 : 2;
}

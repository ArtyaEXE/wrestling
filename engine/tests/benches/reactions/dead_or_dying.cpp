#include "../machine_compare.h"
#include "game/lifebar.h"
#include "game/reactions.h"
#include "xlat/eq.h"

// REACT1's #dead_or_dying (ANI_CODE of xxx_aborted_attach_anim): the status bit and the returned flags, for both
// players, with and without life, with and without I_WILL_DIE, over the incoming ANIMODE and status flags.
int check_dead_or_dying()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace L = eq::lifebar_asm;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto blank = original.ram;
    unsigned cases = 0, statuses = 0;
    for (unsigned player : {0u, 1u})
        for (unsigned life : {0u, 1u})
            for (unsigned dying : {0u, 1u})
                for (uint32_t animode : {0x0208u, 0x0008u, 0x0200u, 0u})
                    for (uint32_t st : {0x30u, 0x20000030u, 0x80000030u, 0x50000030u}) {
                        for (auto *m : {&original, &port}) {
                            m->ram = blank;
                            game_ram_bytes = m->ram.data();
                            gsp_native_clear();
                            auto &c = m->cpu;
                            auto sym = [&](const char *s) { return m->symbol(s); };
                            for (auto &r : c.r) r = 0;
                            gsp_set_st(&c, st);
                            c.r[SP] = eq::sys::STCKST;
                            const auto w = sym("SPRCSTR") + player * eq::mproc::SPRCSIZ;
                            c.r[A13] = w;
                            wr_word(&c, w + P::PLYRNUM, player);
                            wr_word(&c, w + P::ANIMODE, animode);
                            wr_word(&c, w + P::I_WILL_DIE, dying);
                            wr_word(&c, sym("life_data") + L::PLT_SIZE * player + L::PLT_LIFE, life);
                            if (m == &port && (!register_life_data(sym, error) || !register_reactions(sym, error))) {
                                std::fprintf(stderr, "%s\n", error.c_str());
                                return 2;
                            }
                            const auto entry = sym("__blk503#dead_or_dying");
                            if (!entry || !call(&c, entry)) return m == &port ? 1 : 2;
                            if (m == &port && !gsp_native_find(entry)->calls) return 2;
                        }
                        const auto w = original.symbol("SPRCSTR") + player * eq::mproc::SPRCSIZ;
                        game_ram_bytes = original.ram.data();
                        const bool status = rd_word(&original.cpu, w + P::ANIMODE) & eq::anim::MODE_STATUS;
                        if (status != (!life || dying)) return 2;  // the reference: dead or bound to die
                        if (!machine_comparison::same(original, port)) {
                            std::fprintf(stderr, "dead_or_dying player %u life %u dying %u animode %04x st %08x: "
                                         "ST %08x/%08x\n", player, life, dying, animode, st,
                                         gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
                            return 1;
                        }
                        statuses += status;
                        ++cases;
                    }
    std::printf("%u dead_or_dying cases matched (%u set the status), with the returned flags\n", cases, statuses);
    return 0;
}

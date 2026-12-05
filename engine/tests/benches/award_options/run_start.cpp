#include "../machine_compare.h"
#include "game/walk.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
bool register_award_options(const SymbolLookup &, std::string &);
}

int check_run_start()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine a, b, direct;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) || !direct.init("../../xlat", error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state") || !direct.load_state("ladder.state")) return 2;
    unsigned runs = 0, direct_runs = 0, hints = 0;
    for (unsigned variant = 0; variant < 4; ++variant) {
        for (unsigned wrestler = 0; wrestler < 10; ++wrestler) for (unsigned stick = 0; stick < 16; ++stick) {
            for (auto *m : {&a, &b, &direct}) {
                if (m == &direct && (variant & 2)) continue;
                auto sym = [&](const char *n){return m->symbol(n);};
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                gsp_set_st(&c, 0x30);
                c.r[SP] = eq::sys::STCKST;
                const auto w = c.r[A13] = sym("SPRCSTR");
                wr_word(&c, w + P::WRESTLERNUM, wrestler);
                wr_word(&c, w + P::PLYRNUM, wrestler % 4);
                wr_word(&c, w + P::PLYR_SIDE, wrestler & 1);
                wr_word(&c, w + P::FACING_DIR, 5);
                wr_word(&c, w + P::NEW_FACING_DIR, 10);
                wr_word(&c, w + P::STICK_VAL_CUR, stick);
                for (auto field : {P::GETUP_TIME, P::USR_VAR1, P::RUN_TIME, P::DELAY_BUTNS, P::MOVE_DIR})
                    wr_word(&c, w + field, 0x125);
                wr_word(&c, w + P::PLYRMODE, variant & 1 ? P::MODE_DEAD : P::MODE_WAITANIM);
                wr_long(&c, sym("match_time"), 100);
                wr_long(&c, sym("p1dufus_msg_flags"), 0xaaaaaaaa);
                wr_long(&c, sym("p2dufus_msg_flags"), 0x55555555);
                if (m != &a && (!register_award_options(sym,error) || !register_anim(sym,error))) return 2;
                // Half the cases start at the public script and exercise ANI_DETACH before the callback.
                const auto entry = variant & 2 ? sym("change_anim1a") : sym("__blk373#setup_run");
                c.r[A0] = sym("start_run_anim");
                if (m == &direct) {
                    if (!start_fighter_run(&c, w)) return 1;
                    continue;
                }
                if (!call(&c, entry)) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
            }
            if (!(variant & 2)) {
                constexpr uint32_t kept = (1u << SP) | (1u << A13);
                if (!machine_comparison::same(a, direct, 256, ~kept, 0)) {
                    std::fprintf(stderr,"direct run variant %u wrestler %u stick %u\n", variant,wrestler,stick);
                    return 1;
                }
                ++direct_runs;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"run variant %u wrestler %u stick %u ST %08x/%08x\n", variant,wrestler,stick,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            ++runs;
        }
    }
    for (auto name : {"dufus_msg_off", "reset_dufus_msgs"})
        for (unsigned player : {0u,1u,2u,0xffffu}) for (unsigned side : {0u,1u,0x80u})
            for (unsigned message : {0u,1u,2u,3u,4u,32u,33u}) {
                for (auto *m : {&a,&b}) {
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *n){return m->symbol(n);};
                    auto &c = m->cpu;
                    gsp_set_st(&c, 0xf0000030);
                    c.r[SP] = eq::sys::STCKST;
                    c.r[A13] = sym("SPRCSTR"); c.r[A1] = message; c.r[A0] = side;
                    wr_word(&c,c.r[A13] + P::PLYRNUM,player);
                    wr_word(&c,c.r[A13] + P::PLYR_SIDE,side);
                    wr_long(&c,sym("p1dufus_msg_flags"),~0u);
                    wr_long(&c,sym("p2dufus_msg_flags"),0xadcd1237u);
                    if (m == &b && !register_award_options(sym,error)) return 2;
                    const auto entry = sym(name);
                    if (!call(&c,entry)) return m == &a ? 2 : 1;
                    if (m == &b && !gsp_native_find(entry)->calls) return 2;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr,"%s player %u side %u message %u\n", name,player,side,message);
                    return 1;
                }
                ++hints;
            }
    std::printf("%u reference and %u direct running starts matched, along with %u hint changes\n",runs,direct_runs,hints);
    return 0;
}

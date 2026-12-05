#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/roll_uppercut.h"

namespace {
using namespace wwf;
using namespace game;
namespace G = eq::game;
namespace P = eq::plyr;
enum Condition { ready, late, last_tick, blocked_animation, immobilized, pending };
struct Sequence {
    const char *name;
    unsigned first, forward, finish, mode;
    Condition condition;
    bool queues;
};
constexpr auto punch = G::B_SPUNCH;
const Sequence sequences[] = {
    {"running", G::J_DOWN, G::J_TOWARD, punch, P::MODE_RUNNING, ready, true},
    {"up-toward", G::J_DOWN, G::J_UP_TOWARD, punch, P::MODE_NORMAL, ready, true},
    {"down-toward", G::J_DOWN, G::J_DOWN_TOWARD, punch | G::J_AWAY, P::MODE_NORMAL, ready, true},
    {"wrong start", G::J_DOWN_TOWARD, G::J_TOWARD, punch, P::MODE_NORMAL, ready, false},
    {"wrong direction", G::J_DOWN, G::J_AWAY, punch, P::MODE_NORMAL, ready, false},
    {"extra button", G::J_DOWN, G::J_TOWARD, punch | G::B_BLOCK, P::MODE_NORMAL, ready, false},
    {"last input tick", G::J_DOWN, G::J_TOWARD, punch, P::MODE_NORMAL, last_tick, true},
    {"deadline", G::J_DOWN, G::J_TOWARD, punch, P::MODE_NORMAL, late, false},
    {"uninterruptible", G::J_DOWN, G::J_TOWARD, punch, P::MODE_NORMAL, blocked_animation, false},
    {"immobilized", G::J_DOWN, G::J_TOWARD, punch, P::MODE_NORMAL, immobilized, false},
    {"pending move", G::J_DOWN, G::J_TOWARD, punch, P::MODE_NORMAL, pending, false},
    {"turnbuckle", G::J_DOWN, G::J_TOWARD, punch, P::MODE_ONTURNBKL, ready, false},
    {"holding", G::J_DOWN, G::J_TOWARD, punch, P::MODE_HEADHOLD, ready, false},
    {"held", G::J_DOWN, G::J_TOWARD, punch, P::MODE_HEADHELD, ready, false}
};
uint32_t wake;
int observe_sleep(gsp_t *c) { wake = gsp_pop(c); c->pc = kGspBack; return 1; }
}

int check_input()
{
    machine::Machine orig, port;
    std::string error;
    if (!orig.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto initial = orig.ram;
    const auto start = orig.symbol("hrt_roll_uppercut"), attack = orig.symbol("hrt_roll_uppercut_anim");
    unsigned sleeps = 0, bytes = 0, queued = 0;
    for (unsigned side : {0u, 1u}) for (const auto &seq : sequences) {
        const auto fighter = orig.symbol("SPRCSTR") + (side + 1) * eq::mproc::SPRCSIZ;
        sound_bench::Output sounds[2];
        uint32_t next[] = {start, start};
        constexpr unsigned first = 3;
        const auto finish = seq.condition == late ? first + eq::display::TSEC :
                            seq.condition == last_tick ? first + eq::display::TSEC - 1 : first + 3;
        for (unsigned tick = 0; tick <= finish + 1; ++tick) {
            const unsigned input = tick == first ? seq.first : tick == first + 2 ? seq.forward :
                                   tick == finish ? seq.finish : 0;
            for (auto *m : {&orig, &port}) {
                const bool native = m == &port;
                auto &c = m->cpu;
                if (!tick) m->ram = initial;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                auto sym = [&](const char *n){ return m->symbol(n); };
                if (!tick) {
                    gsp_set_st(&c, side ? 0xf0000030 : 0x30);
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x32100000 + i;
                    c.r[SP] = eq::sys::STCKST; c.r[A13] = sym("SPRCSTR"); c.r[A8] = fighter;
                    wr_word(&c, fighter + P::PLYR_SIDE, side);
                    wr_word(&c, fighter + P::RUN_TIME, 37);
                    wr_word(&c, fighter + P::PLYRMODE, seq.mode);
                    wr_word(&c, fighter + P::ANIMODE, seq.condition == blocked_animation ? 1u << eq::anim::MODE_UNINT_BIT : 0);
                    wr_word(&c, fighter + P::IMMOBILIZE_TIME, seq.condition == immobilized);
                    sounds[native].attach(*m); sound_bench::prepare(*m);
                }
                if (tick == finish && seq.condition == pending) wr_long(&c, fighter + P::SPECIAL_MOVE_ADDR, start);
                // Only these two fields carry fresh edges; the current buttons remain held.
                wr_word(&c, fighter + P::STICK_REL_NEW, input & G::J_ALL);
                wr_word(&c, fighter + P::BUT_VAL_DOWN, (input & ~G::J_ALL) >> 4);
                wr_word(&c, fighter + P::BUT_VAL_CUR, 31);
                if ((native && !register_roll_uppercut(sym, error)) ||
                    !gsp_native_register(sym("PRCSLP"), 1, observe_sleep, "observe uppercut sleep")) return 2;
                const auto from = next[native];
                wake = 0;
                if (!gsp_run_until(&c, from, kGspBack) || !wake ||
                    (native && (!gsp_native_find(from) || !gsp_native_find(from)->calls))) return native ? 1 : 2;
                next[native] = wake;
                if (!native && tick == finish) {
                    const auto expected = seq.queues ? attack : seq.condition == pending ? start : 0;
                    if (rd_long(&c, fighter + P::SPECIAL_MOVE_ADDR) != expected ||
                        rd_word(&c, fighter + P::RUN_TIME) != (seq.queues ? 0u : 37u) ||
                        sounds[0].writes.empty() == seq.queues) {
                        std::fprintf(stderr, "uppercut reference %s side %u\n", seq.name, side);
                        return 2;
                    }
                    queued += seq.queues;
                }
            }
            if (next[0] != next[1] || !machine_comparison::same(orig, port) || sounds[0].writes != sounds[1].writes) {
                std::fprintf(stderr, "uppercut mismatch %s side %u tick %u wake %08x/%08x sound %zu/%zu\n",
                    seq.name, side, tick, next[0], next[1], sounds[0].writes.size(), sounds[1].writes.size());
                return 1;
            }
            ++sleeps;
        }
        bytes += unsigned(sounds[0].writes.size());
    }
    std::printf("%zu sequences, %u sleeps, %u uppercuts and %u sound bytes matched\n",
                2 * std::size(sequences), sleeps, queued, bytes);
    return 0;
}

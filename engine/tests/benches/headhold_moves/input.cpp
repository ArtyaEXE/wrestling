#include "../watcher_sequence.h"
#include "game/headhold_moves.h"

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace G = eq::game;
struct Move { const char *entry; unsigned first, second, button; };
constexpr Move moves[] = {
    {"bam_hdhold_pogo", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"bam_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
    {"hrt_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
    {"hrt_hdhold_ddt", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"hrt_hdhold_faceslam", G::J_DOWN, G::J_TOWARD, G::B_PUNCH},
    {"dnk_hdhold_slam", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"dnk_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
    {"lex_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
    {"lex_hdhold_elbow_face", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"lex_hdhold_graboh", G::J_DOWN, G::J_TOWARD, G::B_KICK},
    {"rzr_hdhold_edge", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
    {"rzr_hdhold_pile", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"rzr_hdhold_rug", G::J_DOWN, G::J_DOWN, G::B_KICK},
    {"shn_hdhold_suplex", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"shn_hdhold_kicktoss", G::J_TOWARD, G::J_TOWARD, G::B_KICK},
    {"shn_hdhold_frank", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
    {"shn_hdhold_butts", G::J_TOWARD, G::J_TOWARD, G::B_SKICK},
    {"und_hdhold_neckbrk", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
    {"und_hdhold_faceslam", G::J_DOWN, G::J_DOWN, G::B_KICK},
    {"und_hdhold_pile", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"yok_hdhold_suplex", G::J_DOWN, G::J_DOWN, G::B_SKICK},
    {"yok_hdhold_scissor", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH},
};
enum Case { attack, reverse, diagonal, wrong_direction, extra_button, pending, lost_hold, dying,
            frozen_attacker, frozen_defender, getting_up, waiting_for_hold, last_tick, expired, count };
using watcher_bench::wake;
struct Output {
    sound_bench::Output port;
    decltype(machine::Machine::sound_byte) record;
    uint32_t fighter;
    std::vector<uint32_t> animations;
    void attach(machine::Machine &m, uint32_t owner)
    {
        port.attach(m);
        record = m.sound_byte;
        fighter = owner;
        m.user = this;
        m.sound_byte = [](void *user, int byte) {
            auto &s = *static_cast<Output *>(user);
            s.animations.push_back(rd_long(s.port.cpu, s.fighter + P::SPECIAL_MOVE_ADDR));
            s.record(&s.port, byte);
        };
    }
};
}

int check_input()
{
    machine::Machine orig, port;
    std::string error;
    if (!orig.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto initial = orig.ram;
    unsigned runs[2] = {}, sleeps[2] = {}, attacks[2] = {};
    for (bool direct : {false, true}) for (const auto &move : moves)
    for (unsigned side : {0u, 1u}) for (int trial = 0; trial < count; ++trial) {
        const auto entry = orig.symbol(move.entry), process = orig.symbol("SPRCSTR");
        const auto fighter = process + (1 + side) * eq::mproc::SPRCSIZ;
        const auto target = process + 3 * eq::mproc::SPRCSIZ;
        const bool defender = trial == reverse || trial == dying || trial == frozen_defender;
        uint32_t next[] = {entry, entry};
        Output sounds[2];
        const unsigned first = 3;
        const auto finish = trial == expired ? first + 60 : trial == last_tick ? first + 59 : first + 4;
        for (unsigned tick = 0; tick <= finish + 1; ++tick) {
            for (auto *m : {&orig, &port}) {
                const bool native = m == &port;
                auto &c = m->cpu;
                if (!tick) m->ram = initial;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                auto sym = [&](const char *n) { return m->symbol(n); };
                if (!tick) {
                    gsp_set_st(&c, side ? 0xf0000030 : 0x30);
                    for (auto &r : c.r) r = 0;
                    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
                    c.r[SP] = eq::sys::STCKST;
                    c.r[A8] = fighter;
                    c.r[A13] = process;
                    wr_word(&c, fighter + P::PLYRNUM, side);
                    wr_word(&c, fighter + P::PLYR_SIDE, side);
                    wr_word(&c, fighter + P::GETUP_TIME, trial == getting_up);
                    wr_word(&c, fighter + P::PLYRMODE, trial == waiting_for_hold ? P::MODE_NORMAL : P::MODE_HEADHOLD);
                    wr_long(&c, fighter + P::WHOIHIT, target);
                    wr_long(&c, fighter + P::WHOHITME, target + eq::mproc::SPRCSIZ);
                    sounds[native].attach(*m, fighter);
                    sound_bench::prepare(*m);
                    wr_word(&c, sym("ENDLESS_SOUND"), 1);
                    const auto channel = sym("WHICH_CHANNEL");
                    wr_long(&c, channel, sym("chan1pri"));
                    wr_long(&c, channel + 32, sym("chan2pri"));
                    wr_word(&c, channel + 64, 0x1234);
                }
                unsigned edge = tick == first ? move.first : tick == first + 2 ? move.second : tick == finish ? move.button | G::J_AWAY : 0;
                if (trial == diagonal && tick == first + 2) edge |= G::J_UP;
                if (trial == wrong_direction && tick == first) edge = G::J_AWAY;
                if (tick == finish) {
                    if (trial == extra_button) edge |= G::B_BLOCK;
                    if (trial == pending) wr_long(&c, fighter + P::SPECIAL_MOVE_ADDR, entry);
                    if (trial == lost_hold) wr_word(&c, fighter + P::PLYRMODE, P::MODE_NORMAL);
                    if (defender) wr_word(&c, fighter + P::PLYRMODE, P::MODE_HEADHELD);
                    if (trial == dying) wr_word(&c, fighter + P::I_WILL_DIE, 1);
                    if (trial == frozen_attacker || trial == frozen_defender) wr_word(&c, fighter + P::IMMOBILIZE_TIME, 1);
                }
                wr_word(&c, fighter + P::STICK_REL_NEW, edge & G::J_ALL);
                wr_word(&c, fighter + P::BUT_VAL_DOWN, (edge & ~G::J_ALL) >> 4);
                const bool direct_candidate = direct && native;
                if ((native && !register_headhold_moves(sym, error)) ||
                    (direct_candidate ? !register_process_lifecycle(sym, error) :
                     !gsp_native_register(sym("PRCSLP"), 1, watcher_bench::boundary, "observe headhold sleep"))) {
                    std::fprintf(stderr, "registration %s\n", error.c_str()); return 2;
                }
                const auto from = next[native];
                wake = 0;
                const bool handled = direct_candidate ? watcher_bench::direct_task_exit(*m, from) :
                    gsp_run_until(&c, from, kGspBack) != 0;
                if (!handled || !wake ||
                    (native && !direct_candidate && (!gsp_native_find(from) || !gsp_native_find(from)->calls)))
                    return native ? 1 : 2;
                next[native] = wake;
                if (!native && tick == finish) {
                    const bool success = c.r[A0] == 20;
                    const bool expect = trial == attack || trial == reverse || trial == last_tick ||
                        (trial == diagonal && move.first == G::J_DOWN && move.second == G::J_TOWARD) ||
                        (trial == getting_up && std::string(move.entry).find("shn_") != 0);
                    if (success != expect) {
                        std::fprintf(stderr, "headhold reference %s trial %d side %u expected %d\n", move.entry, trial, side, expect);
                        return 2;
                    }
                    attacks[direct] += success;
                }
            }
            if (next[0] != next[1] || !watcher_bench::same_boundary(orig, port, direct, false) ||
                !watcher_bench::same_sound(sounds[0].port, sounds[1].port, direct) || sounds[0].animations != sounds[1].animations) {
                std::fprintf(stderr, "headhold %s mismatch %s side %u trial %d tick %u wake %08x/%08x status %08x/%08x\n",
                    direct ? "direct" : "legacy", move.entry, side, trial, tick, next[0], next[1],
                    gsp_get_st(&orig.cpu), gsp_get_st(&port.cpu));
                return 1;
            }
            ++sleeps[direct];
        }
        ++runs[direct];
    }
    for (bool direct : {false, true})
        std::printf("%u %s sequences, %u sleeps, %u attacks matched\n", runs[direct], direct ? "direct" : "legacy",
                    sleeps[direct], attacks[direct]);
    return 0;
}

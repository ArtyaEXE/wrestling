#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/grab_toss.h"

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace G = eq::game;

struct Fighter { const char *entry; unsigned reach; };
constexpr Fighter fighters[] = {
    {"bam_grab_toss_air", 104}, {"hrt_grab_toss_air", 112}, {"dnk_grab_toss_air", 108},
    {"lex_grab_toss_air", 108}, {"rzr_grab_toss_air", 104}, {"shn_grab_toss_air", 108},
    {"und_grab_toss_air", 104}, {"yok_grab_toss_air", 108}
};
enum class Case { near, limit, far, air1, air2, leap, down, dead, held, locked, bad_edge,
                  extra_button, pending, last_tick, timeout, dead_process };
uint32_t wake;
int observe_sleep(gsp_t *c) { wake = gsp_pop(c); c->pc = kGspBack; return 1; }

bool compare(machine::Machine &orig, machine::Machine &port, const Fighter &f, unsigned side,
             Case trial, unsigned &sleeps, unsigned &queued)
{
    const bool taker = std::string(f.entry) == "und_grab_toss_air";
    const auto entry = orig.symbol(f.entry), process = orig.symbol("SPRCSTR");
    const auto fighter = process + (1 + side) * eq::mproc::SPRCSIZ;
    const auto opponent = process + 3 * eq::mproc::SPRCSIZ;
    const auto original_mode = trial == Case::dead_process ? P::MODE_DEAD : P::MODE_RUNNING;
    const uint32_t attachment = opponent;
    uint32_t next[] = {entry, entry};
    sound_bench::Output sounds[2];
    const unsigned first = 3;
    const auto finish = trial == Case::timeout ? first + 40 : trial == Case::last_tick ? first + 39 : first + 3;
    const bool success = trial == Case::near || trial == Case::limit || trial == Case::leap ||
        trial == Case::air1 || trial == Case::air2 || trial == Case::last_tick || trial == Case::dead_process;
    const auto retry = finish + (success ? 22 : 3);
    for (unsigned tick = 0; tick <= retry + 3;) {
        auto edge = tick == first || tick == first + 2 || tick == retry || tick == retry + 1 ? G::J_AWAY :
                    tick == finish || tick == retry + 2 ? G::B_PUNCH | G::J_TOWARD : 0u;
        if (trial == Case::bad_edge && tick == first + 2) edge = G::J_DOWN_AWAY;
        if (trial == Case::extra_button && tick == finish) edge |= G::B_BLOCK;
        for (auto *m : {&orig, &port}) {
            const bool native = m == &port;
            auto &c = m->cpu;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            auto sym = [&](const char *name) { return m->symbol(name); };
            if (!tick) {
                gsp_set_st(&c, side ? 0xf0000030 : 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x32100000 + i;
                c.r[SP] = eq::sys::STCKST;
                c.r[A13] = process;
                c.r[A8] = fighter;
                wr_word(&c, fighter + P::PLYR_SIDE, side);
                wr_word(&c, process + P::FACING_DIR, side << G::MOVE_UP_BIT);
                wr_word(&c, fighter + P::FACING_DIR, (!side) << G::MOVE_UP_BIT);
                wr_word(&c, fighter + P::CLOSEST_NUM, 3);
                wr_long(&c, sym("process_ptrs") + 3 * 32, opponent);
                const bool beyond = trial == Case::far || trial == Case::air1 || trial == Case::air2 || trial == Case::leap;
                const auto distance = trial == Case::near ? f.reach - 1 : f.reach + unsigned(beyond);
                wr_word(&c, fighter + P::CLOSEST_DIST, distance);
                wr_word(&c, opponent + P::ATTACK_TYPE, trial == Case::leap ? eq::damage::AT_LEAPING : 0);
                wr_word(&c, opponent + P::PLYRMODE, trial == Case::air1 ? P::MODE_INAIR : trial == Case::air2 ? P::MODE_INAIR2 :
                    trial == Case::down ? P::MODE_ONGROUND : trial == Case::dead ? P::MODE_DEAD : P::MODE_NORMAL);
                wr_word(&c, process + P::PLYRMODE, original_mode);
                wr_word(&c, fighter + P::PLYRMODE, trial == Case::held ? P::MODE_HEADHOLD : P::MODE_NORMAL);
                wr_word(&c, fighter + P::ANIMODE, trial == Case::locked ? 1u << eq::anim::MODE_UNINT_BIT : 0);
                wr_long(&c, fighter + P::ATTACH_PROC, attachment);
                sounds[native].attach(*m);
                sound_bench::prepare(*m);
                wr_word(&c, sym("ENDLESS_SOUND"), 1);
                const auto channel = sym("WHICH_CHANNEL");
                wr_long(&c, channel, sym("chan1pri"));
                wr_long(&c, channel + 32, sym("chan2pri"));
                wr_word(&c, channel + 64, 0x1234);
            }
            if (tick == finish && trial == Case::pending) wr_long(&c, fighter + P::SPECIAL_MOVE_ADDR, entry);
            if (tick >= retry - 1) {
                if (tick <= retry) wr_long(&c, fighter + P::SPECIAL_MOVE_ADDR, 0);
                wr_word(&c, fighter + P::CLOSEST_DIST, f.reach);
                wr_word(&c, fighter + P::ANIMODE, 0);
                wr_word(&c, fighter + P::PLYRMODE, P::MODE_NORMAL);
                wr_word(&c, opponent + P::PLYRMODE, P::MODE_NORMAL);
            }
            wr_word(&c, fighter + P::STICK_REL_NEW, edge & G::J_ALL);
            wr_word(&c, fighter + P::BUT_VAL_DOWN, (edge & ~G::J_ALL) >> 4);
            std::string error;
            if ((native && !register_grab_toss(sym, error)) ||
                !gsp_native_register(sym("PRCSLP"), 1, observe_sleep, "observe grab toss sleep")) {
                std::fprintf(stderr, "registration %s\n", error.c_str()); return false;
            }
            const auto from = next[native];
            wake = 0;
            if (!gsp_run_until(&c, from, kGspBack) || !wake ||
                (native && (!gsp_native_find(from) || !gsp_native_find(from)->calls))) return false;
            next[native] = wake;
            if (!native && (tick == finish || tick == retry + 2)) {
                const bool expect = tick != finish || success;
                const auto move = rd_long(&c, fighter + P::SPECIAL_MOVE_ADDR);
                if ((move && move != entry) != expect || (expect && c.r[A0] != 20) ||
                    rd_long(&c, fighter + P::ATTACH_PROC) != (taker && expect ? 0u : attachment) ||
                    rd_word(&c, process + P::PLYRMODE) != (taker && expect && original_mode != P::MODE_DEAD ? P::MODE_NORMAL : original_mode)) {
                    std::fprintf(stderr, "grab toss reference %s %u %u tick %u move %08x\n", f.entry, side, unsigned(trial), tick, move);
                    return false;
                }
                queued += expect;
            }
        }
        if (next[0] != next[1] || !machine_comparison::same(orig, port) || sounds[0].writes != sounds[1].writes) {
            std::fprintf(stderr, "grab toss mismatch %s side %u case %u tick %u wake %08x/%08x status %08x/%08x sound %zu/%zu\n",
                f.entry, side, unsigned(trial), tick, next[0], next[1], gsp_get_st(&orig.cpu), gsp_get_st(&port.cpu),
                sounds[0].writes.size(), sounds[1].writes.size());
            return false;
        }
        ++sleeps;
        tick += orig.cpu.r[A0];
    }
    return true;
}
}

int check_input()
{
    machine::Machine orig, port;
    std::string error;
    if (!orig.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto initial = orig.ram;
    unsigned sleeps = 0, queued = 0, runs = 0;
    for (const auto &f : fighters) for (unsigned side : {0u, 1u})
        for (unsigned i = 0; i <= unsigned(Case::dead_process); ++i) {
            orig.ram = port.ram = initial;
            if (!compare(orig, port, f, side, Case(i), sleeps, queued)) return 1;
            ++runs;
        }
    std::printf("%u sequences, %u sleeps and %u throws matched\n", runs, sleeps, queued);
    return 0;
}

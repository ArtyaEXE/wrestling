#include "../machine_compare.h"
#include "../process_pool.h"
#include "../sound_writes.h"
#include "game/hold_combos.h"
#include <algorithm>

namespace {
using namespace wwf;
using namespace game;
namespace G = eq::game;
namespace P = eq::plyr;
struct Move { const char *name; unsigned button; };
const Move moves[] = {
    {"bam_hdhold_combo1",G::B_SPUNCH}, {"bam_hdhold_combo2",G::B_PUNCH},
    {"hrt_hdhold_combo1",G::B_PUNCH}, {"hrt_hdhold_combo2",G::B_SKICK},
    {"dnk_hdhold_combo1",G::B_SPUNCH}, {"dnk_hdhold_combo2",G::B_SKICK},
    {"lex_hdhold_combo1",G::B_SKICK}, {"lex_hdhold_combo2",G::B_KICK},
    {"rzr_hdhold_combo1",G::B_SPUNCH}, {"rzr_hdhold_combo2",G::B_KICK},
    {"shn_hdhold_combo1",G::B_PUNCH}, {"shn_hdhold_combo2",G::B_KICK},
    {"und_hdhold_combo1",G::B_SKICK}, {"und_hdhold_combo2",G::B_KICK},
    {"yok_hdhold_combo1",G::B_SPUNCH}, {"yok_hdhold_combo2",G::B_PUNCH}
};
enum Case { clean, last_tick, expired, extra_direction, extra_button, special_pending, changed_mode,
            immobilized, choke, held, low_meter, reversal, dying, cases };
uint32_t wake;
int sleep_boundary(gsp_t *c) { wake = gsp_pop(c); c->pc = kGspBack; return 1; }

// Doink stops the active sound before assigning SMART_TARGET. Both orders have
// the same final RAM, so observe that field at the actual board writes.
struct ComboSound {
    sound_bench::Output output;
    decltype(machine::Machine::sound_byte) record;
    uint32_t fighter;
    std::vector<uint32_t> targets;

    void attach(machine::Machine &m, uint32_t wrestler)
    {
        output.attach(m);
        record = m.sound_byte;
        fighter = wrestler;
        m.user = this;
        m.sound_byte = [](void *user, int byte) {
            auto &sound = *static_cast<ComboSound *>(user);
            sound.targets.push_back(rd_long(sound.output.cpu, sound.fighter + P::SMART_TARGET));
            sound.record(&sound.output, byte);
        };
    }
};
}

int check_sequences()
{
    machine::Machine orig, port;
    std::string error;
    if (!orig.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto initial = orig.ram;
    unsigned sleeps = 0, attacks = 0, sound_bytes = 0;
    for (unsigned id = 0; id < std::size(moves); ++id) for (int scenario = 0; scenario < cases; ++scenario) {
        const auto &move = moves[id];
        const auto fighter = orig.symbol("SPRCSTR") + eq::mproc::SPRCSIZ;
        const auto opponent = fighter + eq::mproc::SPRCSIZ;
        const auto entry = orig.symbol(move.name);
        uint32_t next[] = {entry, entry};
        ComboSound sound[2];
        const int press = scenario == expired ? 62 : scenario == last_tick ? 61 : 5;
        for (int tick = 0; tick <= press + 1; ++tick) {
            for (auto *m : {&orig,&port}) {
                auto &c = m->cpu;
                const bool native = m == &port;
                auto sym = [&](const char *name) { return m->symbol(name); };
                if (!tick) m->ram = initial;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                if (!tick) {
                    gsp_set_st(&c, scenario & 1 ? 0xf0000030 : 0x30);
                    for (unsigned r = 0; r < 32; ++r) c.r[r] = 0;
                    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
                    c.r[A13] = sym("SPRCSTR"); c.r[A8] = fighter; c.r[SP] = eq::sys::STCKST;
                    wr_word(&c, fighter + P::PLYRNUM, id % 2);
                    wr_word(&c, fighter + P::PLYR_SIDE, id % 2);
                    wr_word(&c, fighter + P::PLYRMODE, P::MODE_HEADHOLD);
                    wr_long(&c, fighter + P::WHOIHIT, opponent);
                    wr_long(&c, fighter + P::WHOHITME, opponent + eq::mproc::SPRCSIZ);
                    wr_word(&c, sym("instant_combos_on"), scenario != low_meter && scenario != reversal && scenario != dying);
                    sound[native].attach(*m, fighter);
                    sound_bench::prepare(*m);
                    if (id == 5 && scenario == clean) wr_word(&c, sym("ENDLESS_SOUND"), 1);
                }
                unsigned stick = (tick == 2 || tick == 3) ? G::J_TOWARD : 0;
                unsigned buttons = 0;
                if (tick == press) {
                    buttons = move.button >> 4;
                    if (scenario == extra_direction) stick = G::J_AWAY;
                    if (scenario == extra_button) buttons |= G::B_BLOCK >> 4;
                    if (scenario == special_pending) wr_long(&c, fighter + P::SPECIAL_MOVE_ADDR, entry);
                    if (scenario == changed_mode) wr_word(&c, fighter + P::PLYRMODE, P::MODE_NORMAL);
                    if (scenario == immobilized) wr_word(&c, fighter + P::IMMOBILIZE_TIME, 1);
                    if (scenario == choke) wr_long(&c, fighter + P::ANIBASE, sym("und_sliding_choke_anim"));
                    if (scenario == held || scenario == reversal || scenario == dying)
                        wr_word(&c, fighter + P::PLYRMODE, P::MODE_HEADHELD);
                    if (scenario == dying) wr_word(&c, fighter + P::I_WILL_DIE, 1);
                }
                wr_word(&c, fighter + P::STICK_REL_NEW, stick);
                wr_word(&c, fighter + P::BUT_VAL_DOWN, buttons);
                if ((native && !register_hold_combos(sym,error)) ||
                    !gsp_native_register(sym("PRCSLP"),1,sleep_boundary,"observe sleep")) {
                    std::fprintf(stderr,"%s\n",error.c_str()); return 2;
                }
                const auto from = next[native]; wake = 0;
                if (!gsp_run_until(&c,from,kGspBack) || !wake ||
                    (native && (!gsp_native_find(from) || !gsp_native_find(from)->calls))) {
                    std::fprintf(stderr,"watcher stopped %s case %d tick %d pc %08x\n",move.name,scenario,tick,c.fault_pc);
                    return native ? 1 : 2;
                }
                next[native] = wake;
                if (!native && tick == press) {
                    const bool expected = scenario == clean || scenario == last_tick || scenario == held ||
                        (scenario == extra_direction && id != 3) || (scenario == choke && id/2 != 6) ||
                        (scenario == immobilized && id/2 == 4) || ((scenario == low_meter || scenario == reversal) && id == 10);
                    const bool ran = c.r[A0] == 20;
                    if (ran != expected) {
                        std::fprintf(stderr,"reference case %d %s: cooldown %u\n",scenario,move.name,c.r[A0]); return 2;
                    }
                    attacks += ran;
                }
            }
            if (sound[0].output.writes == sound[1].output.writes && sound[0].targets != sound[1].targets) {
                const auto diff = std::mismatch(sound[0].targets.begin(), sound[0].targets.end(), sound[1].targets.begin());
                std::fprintf(stderr, "hold mismatch %s case %d tick %d target at sound write %zu: %08x/%08x\n",
                    move.name, scenario, tick, size_t(diff.first - sound[0].targets.begin()), *diff.first, *diff.second);
                return 1;
            }
            if (next[0] != next[1] || !machine_comparison::same(orig,port) ||
                sound[0].output.writes != sound[1].output.writes) {
                std::fprintf(stderr,"hold mismatch %s case %d tick %d wake %08x/%08x ST %08x/%08x sound %zu/%zu\n",
                    move.name,scenario,tick,next[0],next[1],gsp_get_st(&orig.cpu),gsp_get_st(&port.cpu),
                    sound[0].output.writes.size(),sound[1].output.writes.size()); return 1;
            }
            ++sleeps;
        }
        const auto &targets = sound[0].targets;
        if (scenario == clean && id == 5 &&
            (targets.empty() || std::any_of(targets.begin(), targets.end(), [](uint32_t v){ return v != 0; }))) return 2;
        // Neither of Bret's headhold combos requests a move sound in BRET.ASM.
        if (scenario == clean && id / 2 == 1 && !targets.empty()) return 2;
        sound_bytes += unsigned(targets.size());
    }
    std::printf("%u sequences, %u sleeps, %u accepted attacks, %u sound bytes matched\n",
                unsigned(std::size(moves))*cases,sleeps,attacks,sound_bytes);
    return attacks && sound_bytes ? 0 : 2;
}

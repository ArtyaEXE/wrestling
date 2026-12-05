// The whole drone tick against the original's drone_main: game memory, the random generator and the
// script cursor, never the scratch registers. This is the contract the handler rewrite must keep:
// the tick may leave A0-A14 anywhere, but the two fighter slots, RAND and the saved cursor must be
// the original's.
//
// The original runs translated (nothing registered, gsp_call pushes the entry frame); the native
// side pushes the same return word and calls advance_drone_tick with the fighter given explicitly.
#include "game/drone_motion.h"
#include "game/drone_script.h"
#include "game/drone_state.h"
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <vector>

namespace wwf::game { bool register_drone_ai(const SymbolLookup &, std::string &); }

namespace {

using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace G = eq::game;
namespace Dm = eq::damage;

struct Case {
    uint32_t me_x, me_z, opp_x, opp_z;
    uint32_t mode, opp_mode, behavior, delay, skill_msl, cursor;
    uint32_t charge_buttons, charge_ticks, getup, opp_getup;
    uint32_t opp_attack_in, opp_attack_type, control, flags, seed, hcount;
    // The deterministic neighbours: the process table with the opponent as the target (slot 0), and the
    // two fighters' nearest-target distances - the team ranking compares them.
    bool table;
    uint32_t opp_team, me_distance, opp_distance;
};

void prepare(machine::Machine &m, const Case &k)
{
    auto &c = m.cpu;
    const auto me = m.symbol("SPRCSTR"), opponent = me + eq::mproc::SPRCSIZ;
    std::fill_n(m.ram.begin() + (me - machine::kRamBase) / 8, 2 * eq::mproc::SPRCSIZ / 8, 0);
    gsp_set_st(&c, 0x30);
    for (unsigned i = 0; i < 32; ++i) c.r[i] = i + 32;
    c.r[A9] = kGspBack;
    c.r[A13] = me;
    c.r[A8] = opponent;
    c.r[SP] = eq::sys::STCKST;
    for (auto [fighter, x, z] : {std::tuple{me, k.me_x, k.me_z}, std::tuple{opponent, k.opp_x, k.opp_z}}) {
        wr_word(&c, fighter + P::OBJ_XPOSINT, x);
        wr_word(&c, fighter + P::OBJ_ZPOSINT, z);
        set_fighter_word(&c, fighter, FighterWord::team, 0);
        set_fighter_word(&c, fighter, FighterWord::control_type, k.control);
        set_fighter_word(&c, fighter, FighterWord::character, 2);
        set_fighter_word(&c, fighter, FighterWord::roster_slot, fighter == me ? 1 : 2);
        set_fighter_word(&c, fighter, FighterWord::ring_level, 0);
    }
    set_fighter_word(&c, me, FighterWord::mode, k.mode);
    set_fighter_word(&c, opponent, FighterWord::mode, k.opp_mode);
    set_fighter_word(&c, me, FighterWord::getup_time, k.getup);
    set_fighter_word(&c, opponent, FighterWord::getup_time, k.opp_getup);
    set_fighter_word(&c, opponent, FighterWord::attack_type, k.opp_attack_type);
    set_fighter_word(&c, opponent, FighterWord::attack_time, k.opp_attack_in ? k.opp_attack_in : 0);
    wr_word(&c, me + P::STATUS_FLAGS, k.flags);
    const auto state = drone_state(&c, me);
    state.set(DroneWord::behavior, k.behavior);
    state.set(DroneWord::delay, k.delay);
    state.set(DroneWord::skill, k.skill_msl);
    state.set(DroneWord::charge_buttons, k.charge_buttons);
    state.set(DroneWord::charge_ticks, k.charge_ticks);
    state.set_command(DroneCursor::action, k.cursor);
    state.set_command(DroneCursor::charged_action, m.symbol("drn_combo"));
    if (k.table) {
        // The deterministic neighbours: the opponent is the target (table slot 0); its team decides
        // whether the team scan counts it, and the two distances decide the ranking.
        wr_long(&c, m.symbol("process_ptrs"), opponent);
        set_fighter_word(&c, opponent, FighterWord::team, k.opp_team);
        set_fighter_target(&c, me, k.me_distance, {0, 0, 0}, 0);
        set_fighter_target(&c, opponent, k.opp_distance, {0, 0, 0}, 0);
    }
    wr_long(&c, m.symbol("RAND"), k.seed);
    m.hcount_seed = k.hcount;
    wr_word(&c, m.symbol("PCNT"), 3);
    wr_word(&c, m.symbol("round_tickcount"), 10);
}

const char *const kScripts[] = {"drn_run", "drn_roll", "drn_oppdead", "drn_seekclose", "drn_combo",
                                "drn_inair", "drn_oprun", "drn_opinair", "drn_ontb", "drn_enterring",
                                "slhtoss", "drn_climbtb", "drn_retreat", "drn_taunt", "drn_seek"};

std::vector<Case> cases(const machine::Machine &m)
{
    const uint32_t modes[] = {0, P::MODE_BLOCK, P::MODE_RUNNING, P::MODE_ONGROUND, P::MODE_HEADHELD,
                              P::MODE_HEADHOLD, P::MODE_INAIR2, P::MODE_DEAD, P::MODE_ONTURNBKL,
                              P::MODE_PUPPET, P::MODE_ATTACHED};
    const uint32_t attacks[] = {Dm::AT_MSL, Dm::AT_PUSH, Dm::AT_PUPPET, Dm::AT_LEAPING, Dm::AT_HIPTOSS};
    std::vector<Case> out;
    std::uint32_t seed = 0x9e3779b9u;
    auto pick = [&seed](unsigned n) { seed = 1664525u * seed + 1013904223u; return (seed >> 12) % n; };
    const uint32_t xs[] = {1074, 1334, 814, 1106, 724};
    for (unsigned trial = 0; trial < 900; ++trial) {
        Case k{};
        k.me_x = xs[pick(5)];
        k.me_z = 1023 + pick(5) * 60;
        k.opp_x = xs[pick(5)];
        k.opp_z = 1023 + pick(5) * 60;
        k.mode = modes[pick(11)];
        k.opp_mode = modes[pick(11)];
        k.behavior = static_cast<uint32_t>(static_cast<int32_t>(pick(6)) - 3);
        k.delay = pick(2) ? 0 : pick(5);
        k.skill_msl = pick(30);
        k.cursor = pick(4) ? m.symbol(kScripts[pick(15)]) : 0;
        k.charge_buttons = pick(3) ? 0 : (pick(2) ? 0x1 : 0x2);
        k.charge_ticks = static_cast<uint32_t>(static_cast<int32_t>(pick(4)) - 1);
        k.getup = pick(2) ? 0 : pick(4) * 15;
        k.opp_getup = pick(2) ? 0 : pick(4) * 15;
        k.opp_attack_in = pick(2) ? 0 : pick(40);
        k.opp_attack_type = attacks[pick(5)];
        k.control = pick(4) ? P::PTYPE_DRONE : P::PTYPE_PLAYER;
        k.flags = (pick(5) ? 0u : (1u << P::B_ZOMBIE)) | (pick(6) ? 0u : (1u << P::B_KOD));
        k.seed = 0x1234567u + trial * 2654435761u;
        k.hcount = trial * 13 + 1;
        out.push_back(k);
    }
    // The neighbours the handler rewrite must get right, on both stack depths:
    // - the team ranking: an equal distance (no hang-back), a teammate one step nearer (the drone
    //   hangs back, -3) and the drone nearer than it; the opponent is the teammate in the scan.
    // - the pending charge: the timer expired with the opponent open (the charged action is picked),
    //   with the opponent blocking (it is not), and with one tick left on the timer.
    const auto neighbour = [](uint32_t opp_mode, uint32_t charge_buttons, uint32_t charge_ticks,
                              bool table, uint32_t opp_team, uint32_t me_distance, uint32_t opp_distance) {
        Case k{};
        k.me_x = 1074;
        k.me_z = 1023;
        k.opp_x = 1334;
        k.opp_z = 1023;
        k.mode = 0;
        k.opp_mode = opp_mode;
        k.behavior = 0;
        k.delay = 0;
        k.skill_msl = 10;
        k.cursor = 0;
        k.charge_buttons = charge_buttons;
        k.charge_ticks = charge_ticks;
        k.getup = 0;
        k.opp_getup = 0;
        k.opp_attack_in = 0;
        k.opp_attack_type = Dm::AT_MSL;
        k.control = P::PTYPE_DRONE;
        k.flags = 0;
        k.seed = 0x51ed270bu;
        k.hcount = 77;
        k.table = table;
        k.opp_team = opp_team;
        k.me_distance = me_distance;
        k.opp_distance = opp_distance;
        return k;
    };
    out.push_back(neighbour(0, 0, 0, true, 1, 150, 150));            // equal distances: not hanging back
    out.push_back(neighbour(0, 0, 0, true, 0, 150, 140));            // a teammate one step nearer: hang back
    out.push_back(neighbour(0, 0, 0, true, 0, 140, 150));            // nearer than the teammate: not
    out.push_back(neighbour(0, 2, 1, true, 1, 0, 0));                // charge: the timer expired, the opponent open
    out.push_back(neighbour(P::MODE_BLOCK, 2, 1, true, 1, 0, 0));    // charge: the opponent blocks
    out.push_back(neighbour(0, 2, 2, true, 1, 0, 0));                // charge: one tick left on the timer
    return out;
}
}

int check_tick()
{
    machine::Machine original, native;
    std::string error;
    if (!original.init("../../xlat", error) || !native.init("../../xlat", error)) {
        std::fprintf(stderr, "drone tick: the machines did not start\n");
        return 2;
    }
    const auto me = original.symbol("SPRCSTR"), opponent = me + eq::mproc::SPRCSIZ;
    const auto span = (opponent + eq::mproc::SPRCSIZ - me) / 8;
    const auto entries = cases(original);
    unsigned compared = 0, stopped = 0;
    for (const auto &k : entries) {
        // The original: translated drone_main, entered as the wrestler process calls it.
        gsp_native_clear();
        game_ram_bytes = original.ram.data();
        prepare(original, k);
        const bool ran = gsp_call(&original.cpu, original.symbol("drone_main")) != 0;
        const auto original_random = rd_long(&original.cpu, original.symbol("RAND"));
        const auto original_stopped = original.cpu.stop;
        // The native tick on both stack depths: 0 with the entry word the machine pushes, 1 without
        // it (the game's own call) - both leave the same memory, RAND and cursor.
        for (const uint32_t depth : {0u, 1u}) {
            gsp_native_clear();
            game_ram_bytes = native.ram.data();
            prepare(native, k);
            if (!register_drone_ai([&](const char *name) { return native.symbol(name); }, error)) return 2;
            if (depth == 0) gsp_push(&native.cpu, kGspBack);
            advance_drone_tick(&native.cpu, me, depth);
            if (ran != (native.cpu.stop == 0)) {
                std::fprintf(stderr, "drone tick: trial %u at depth %u stopped differently (original %d, native %d)\n",
                             compared, depth, original_stopped, native.cpu.stop);
                return 1;
            }
            if (!ran) {
                if (depth == 0) ++stopped;
                continue;
            }
            if (rd_long(&native.cpu, native.symbol("RAND")) != original_random) {
                std::fprintf(stderr, "drone tick: trial %u at depth %u RAND %08x vs %08x\n", compared, depth,
                             rd_long(&native.cpu, native.symbol("RAND")), original_random);
                return 1;
            }
            const auto first = original.ram.begin() + (me - machine::kRamBase) / 8;
            const auto second = native.ram.begin() + (me - machine::kRamBase) / 8;
            if (!std::equal(first, first + span, second)) {
                for (uint32_t off = 0; off < span; off += 2) {
                    const uint32_t a = first[off] | (first[off + 1] << 8);
                    const uint32_t b = second[off] | (second[off + 1] << 8);
                    if (a != b) {
                        std::fprintf(stderr,
                                     "drone tick: trial %u at depth %u mode %u/%u cursor %08x: memory at %04x is %04x vs %04x\n",
                                     compared, depth, k.mode, k.opp_mode, k.cursor, off * 8, a, b);
                        break;
                    }
                }
                return 1;
            }
        }
        ++compared;
    }
    std::printf("%u drone ticks matched the original's memory, RAND and cursor on both stack depths (%u stopped early)\n",
                compared, stopped);
    return 0;
}

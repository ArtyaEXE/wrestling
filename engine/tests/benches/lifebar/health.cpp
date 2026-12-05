#include "../machine_compare.h"
#include "game/lifebar.h"
#include "game/damage_rules.h"
#include "game/reactions.h"
#include "xlat/eq.h"
#include <array>
#include <optional>
#include <vector>

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace L = eq::lifebar_asm;
namespace M = eq::mproc;

using Diagnostic = std::array<uint32_t, 3>;
std::vector<Diagnostic> *observed_errors;

int observe_health_error(gsp_t *c)
{
    observed_errors->push_back({c->r[A1], c->r[A2], c->r[SP]});
    return 0;
}

struct Hit {
    unsigned player = 0, status = 1, drones = 1, meter = 64, speed = 0x10000;
    int delta = -24, velocity = 0, direction = 1;
    unsigned mode = P::MODE_NORMAL, attack = P::AMODE_BSTOMP, combo = 0, charge = 0, multiplier = 0;
    bool rumble = false, final = false, buddy = false, same_side = false, teammate = false, drone_target = false;
    bool dead_animation = false, counted = false, counter = true, free = true, full_queue = false;
    unsigned remaining = 3, attacker = 1;
    bool preserve_velocity = false, gap_in_roster = false;
    std::optional<unsigned> wrestler;
};

std::vector<Hit> cases()
{
    std::vector<Hit> all;
    for (unsigned group = 0; group < 9; ++group)
        for (unsigned player : {0u, 1u, 2u}) for (bool human : {false, true})
            for (unsigned source = 0; source < 3; ++source) {
                Hit h;
                h.player = player;
                h.status = group != 0;
                h.drones = group < 6 ? group : 2;
                h.final = group == 6;
                h.buddy = group == 7;
                h.rumble = group == 8;
                h.attacker = source;
                h.drone_target = !human;
                h.same_side = player == 1;
                all.push_back(h);
            }
    for (unsigned value : {0u, 1u, 5u, 6u, 7u, 16u}) for (unsigned mult : {0u,1u,3u})
        for (auto speed : {0x8000u, 0x10000u, 0x18000u}) {
            Hit h;
            h.combo = value; h.multiplier = mult; h.speed = speed;
            all.push_back(h);
        }
    for (int delta : {-40,-31,-30,-29,-21,-20,-19,-10,-1,0,1,163,32767})
        for (unsigned meter : {0u,10u,20u,21u,30u,31u,40u,160u}) for (bool spare : {false, true}) {
            Hit h;
            h.delta = delta; h.meter = meter; h.teammate = spare; h.free = !spare || meter != 40;
            h.status = meter != 10; h.full_queue = !spare;
            all.push_back(h);
        }
    for (unsigned mode = 0; mode <= P::MODE_INAIR2; ++mode)
        for (unsigned path = 0; path < 4; ++path) {
            Hit h;
            h.delta = -100; h.meter = 12; h.mode = mode;
            h.attack = path == 3 ? P::AMODE_BUZZ : 0;
            h.direction = path == 1 ? -1 : path == 2 ? 0 : 1;
            h.velocity = (2 << 16) + (path == 2);
            all.push_back(h);
        }
    for (unsigned player : {0u,1u,2u,5u}) for (unsigned bits = 0; bits < 32; ++bits) {
        Hit h;
        h.player = player; h.rumble = true; h.meter = 15; h.delta = -100; h.drones = 5;
        h.combo = bits & 1; h.charge = bits & 2 ? 16 : 15; h.counted = bits & 4;
        h.counter = bits & 8; h.remaining = bits & 16 ? 1 : 0;
        if (h.combo) h.speed = 0x40000;
        h.dead_animation = bits & 4; h.attack = bits & 16 ? P::AMODE_BLBOWDROP : P::AMODE_BUTTSTOMP;
        all.push_back(h);
    }
    for (unsigned path = 0; path < 6; ++path) {
        Hit h;
        h.meter = path == 0 ? 0 : 10;
        h.delta = path == 0 ? 0 : -60;
        h.mode = path == 0 ? P::MODE_DEAD : P::MODE_NORMAL;
        h.attack = 0;
        h.dead_animation = path == 1;
        if (path == 2) h.attacker = 3;
        if (path == 3) { h.combo = 1; h.charge = 16; h.speed = 0x40000; }
        if (path == 4) { h.player = 1; h.rumble = true; }
        if (path == 5) { h.buddy = h.final = h.rumble = true; }
        all.push_back(h);
    }
    for (bool free : {false, true}) {
        Hit h;
        h.meter = 40; h.delta = -14; h.free = free;
        all.push_back(h);
    }
    for (bool drone : {false, true}) {
        Hit h;
        h.drones = 4;
        h.gap_in_roster = true;
        h.drone_target = drone;
        all.push_back(h);
    }
    for (unsigned wrestler = 0; wrestler <= eq::sound_h::W_LUGER; ++wrestler) {
        if (wrestler == eq::sound_h::W_ADAM) continue;
        for (bool grounded : {false, true}) for (unsigned player : {0u, 1u}) {
            Hit h;
            h.player = player;
            h.rumble = player == 1;
            h.wrestler = wrestler;
            h.mode = grounded ? P::MODE_ONGROUND : P::MODE_NORMAL;
            h.meter = 10;
            h.delta = -100;
            h.attack = 0;
            all.push_back(h);
        }
    }
    // The released fall scripts clear X velocity. End the chosen script immediately to test
    // the rebound just below, at and above the limit, leaving the selection tables intact.
    for (int offset : {-1, 0, 1}) {
        Hit h;
        h.meter = 10; h.delta = -60; h.attack = 0; h.direction = -1;
        h.velocity = (2 << 16) + offset; h.preserve_velocity = true;
        h.wrestler = eq::sound_h::W_LUGER;
        all.push_back(h);
    }
    return all;
}

void setup(machine::Machine &m, const Hit &h)
{
    auto &c = m.cpu;
    auto sym = [&](const char *n) { return m.symbol(n); };
    gsp_set_st(&c, 0x30);
    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x01935000u + i * 64;
    c.r[SP] = eq::sys::STCKST;
    const auto wrestlers = sym("SPRCSTR"), players = sym("process_ptrs"), life = sym("life_data");
    auto proc = [&](unsigned player) { return wrestlers + player * M::SPRCSIZ; };
    const auto target = h.rumble && h.player == 1 ? 0 : h.player;
    const auto hitter_num = target == 0 ? 1u : 0u;
    const auto hitter = proc(hitter_num);
    c.r[A13] = proc(h.player);
    c.r[A12] = c.r[A13] + M::SPRCSIZ - 32;
    c.r[A10] = h.attacker == 0 || h.attacker == 3 ? 0 : h.attacker == 1 ? hitter : proc(6);
    c.r[A1] = h.player; c.r[A0] = h.delta;
    wr_long(&c, sym("ACTIVE"), proc(0));
    wr_long(&c, sym("FREE"), h.free ? sym("PRCSTR") : 0);
    wr_long(&c, sym("PRCSTR"), 0);
    for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) {
        const auto w = proc(i);
        const bool occupied = i < 2 + h.drones && !(h.gap_in_roster && i == 3);
        wr_long(&c, players + i * 32, occupied || i == h.player ? w : 0);
        wr_long(&c, w, 0);
        wr_word(&c, w + P::PLYRNUM, i);
        wr_word(&c, w + P::WRESTLERNUM, i == h.player ? h.wrestler.value_or((i + 2) % 7) : (i + 2) % 7);
        wr_word(&c, w + P::PLYRMODE, h.mode);
        wr_word(&c, w + P::PLYR_SIDE, i == target || (h.teammate && i == 2) || (h.same_side && i == hitter_num) ? 0 : 1);
        wr_word(&c, w + P::PLYR_TYPE, h.drone_target ? P::PTYPE_DRONE : P::PTYPE_PLAYER);
        wr_word(&c, w + P::COMBO_COUNT, i == hitter_num ? h.combo : 0);
        wr_word(&c, w + P::ATTACK_MODE, h.attack);
        wr_word(&c, w + P::ANIMODE, 0x9a51);
        wr_long(&c, w + P::WHOHITME, h.attacker == 3 ? 0 : hitter);
        wr_long(&c, w + P::STATUS_FLAGS, (h.counted ? P::M_COUNTED_DEAD : 0) | (h.dead_animation ? 1u << P::B_DEAD_ANIM : 0));
        wr_word(&c, w + P::DAMAGE_GIVEN, 0xfff0);
        wr_long(&c, w + P::OBJ_XPOS, i == hitter_num ? 100u << 16 : unsigned(100 + h.direction) << 16);
        wr_long(&c, w + P::OBJ_XVEL, h.velocity);
        wr_long(&c, w + P::OBJ_YVEL, 0x10000);
        wr_long(&c, w + P::OBJ_ZVEL, 0x20000);
        wr_word(&c, life + i * L::PLT_SIZE + L::PLT_COMBO_SIZE, h.charge);
        wr_word(&c, life + i * L::PLT_SIZE + L::PLT_LIFE, i == target ? h.meter : 99);
    }
    if (h.preserve_velocity) {
        const auto slot = (sym("lex_fall_back_anim") - machine::kRomBase) / 8;
        m.rom.at(slot) = uint8_t(eq::anim::ANI_END & 0xffu);
        m.rom.at(slot + 1) = uint8_t(eq::anim::ANI_END >> 8);
    }
    wr_word(&c, sym("royal_rumble"), h.rumble); wr_word(&c, sym("buddy_mode_on"), h.buddy);
    wr_word(&c, sym("PSTATUS"), h.status); wr_word(&c, sym("DAM_MULT"), h.multiplier);
    wr_long(&c, sym("speed_adjustment"), h.speed); wr_word(&c, sym("belt_type"), 1);
    wr_long(&c, sym("CURRENT_LADDER"), sym("LADDER") + (h.final ? eq::progress_asm::FINAL_BATTLE - 1 : 0) * 32);
    wr_word(&c, sym("instant_combos_on"), 0); wr_word(&c, sym("PCNT"), 83);
    wr_long(&c, sym("wrestler_count_proc"), h.counter ? sym("PRCSTR") + M::PRCSIZ : 0);
    wr_word(&c, sym("wrestler_count"), h.remaining);
    wr_long(&c, sym("DMAQCUR"), sym("DMAQ") + (h.full_queue ? 0 : 3 * eq::display::BQCELL));
    wr_word(&c, sym("SOUNDSUP"), 0);
}
}

int check_health()
{
    machine::Machine a, b, direct;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) || !direct.init("../../xlat", error)) return 2;
    const auto table = a.symbol("__blk314#damage_mod_table");
    constexpr auto rows = 7u, bytes = 4 * rows;
    if (!table || (table - machine::kRomBase) / 8 + bytes > a.rom.size()) return 2;
    for (unsigned group = 0; group < rows; ++group) {
        for (bool drone : {true, false}) {
            const auto expected = gsp_rd(&a.cpu, table + 32 * group + (drone ? 0 : 16), 16);
            if (combat::match_damage_factor(static_cast<combat::MatchDamageGroup>(group), drone) == expected) continue;
            std::fprintf(stderr, "match group %u has a different %s damage factor\n", group, drone ? "drone" : "player");
            return 1;
        }
    }
    for (auto *m : {&b, &direct}) std::fill_n(m->rom.begin() + (table - machine::kRomBase) / 8, bytes, 0);
    for (const char *name : {"fallbacks_t", "convulse_t"}) {
        const auto address = a.symbol(name);
        const auto offset = (address - machine::kRomBase) / 8;
        constexpr unsigned animation_bytes = 4 * (eq::sound_h::W_LUGER + 1);
        if (!address || offset + animation_bytes > a.rom.size()) return 2;
        for (auto *m : {&b, &direct}) std::fill_n(m->rom.begin() + offset, animation_bytes, 0);
    }
    unsigned number = 0, deaths = 0, written = 0, stack_checks = 0, warning_errors = 0;
    for (const auto &h : cases()) {
        std::vector<int> ports[3];
        std::vector<Diagnostic> errors[3];
        for (auto *m : {&a, &b, &direct}) {
            if (!m->load_state("ladder.state")) return 2;
            gsp_native_clear();
            game_ram_bytes = m->ram.data();
            setup(*m, h);
            auto sym = [&](const char *n) { return m->symbol(n); };
            const unsigned backend = m == &a ? 0 : m == &b ? 1 : 2;
            m->user = &ports[backend];
            m->sound_byte = [](void *u, int byte) { static_cast<std::vector<int> *>(u)->push_back(byte); };
            if (m != &a && (!register_anim(sym,error) || !register_health_adjustment(sym,error))) return 2;
            observed_errors = &errors[backend];
            if (!gsp_native_register(sym("ERRORLOG"), 1, observe_health_error, "health diagnostic")) return 2;
            const auto entry = sym("adjust_health");
            auto &cpu = m->cpu;
            const auto stack = cpu.r[SP];
            // Distinct sentinels catch a write followed by a balanced pop, even on warnings and deaths.
            for (unsigned i = 1; i <= 8; ++i) wr_long(&cpu, stack - 32 * i, 0xdead6000 + i);
            bool ok;
            if (m == &direct) {
                const auto attacker = cpu.r[A10];
                cpu.r[A0] = 1;
                cpu.r[A1] = 6;
                cpu.r[A10] = UINT32_MAX;
                ok = apply_strike_health(&cpu, h.player, attacker, h.delta);
            } else {
                ok = gsp_call(&cpu, entry);
            }
            if (!ok) {
                std::fprintf(stderr,"health case %u %s stopped at %08x\n",number,m==&a ? "original" : "C++",m->cpu.pc);
                return m == &a ? 2 : 1;
            }
            if (m == &b && !gsp_native_find(entry)->calls) return 2;
            if (m == &direct) {
                ++stack_checks;
                for (unsigned i = 1; i <= 8; ++i)
                    if (rd_long(&cpu, stack - 32 * i) != 0xdead6000 + i) {
                        std::fprintf(stderr, "direct damage wrote stack slot %u in case %u\n", i, number);
                        return 1;
                    }
            }
        }
        if (errors[0] != errors[1] || errors[0] != errors[2]) {
            std::fprintf(stderr, "health case %u reported a different diagnostic caller, error code or depth\n", number);
            return 1;
        }
        warning_errors += unsigned(std::count_if(errors[0].begin(), errors[0].end(),
                                                [](const Diagnostic &d) { return d[1] == 4; }));
        if (!machine_comparison::same(a,b) || !machine_comparison::same(a,direct) ||
            ports[0] != ports[1] || ports[0] != ports[2] || a.cmos != b.cmos || a.cmos != direct.cmos ||
            a.fb != b.fb || a.fb != direct.fb) {
            std::fprintf(stderr,"health case %u player %u delta %d meter %u mode %u attack %u ST %08x/%08x\n",
                         number,h.player,h.delta,h.meter,h.mode,h.attack,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
            return 1;
        }
        deaths += a.cpu.c;
        written += unsigned(ports[0].size());
        ++number;
    }
    std::printf("%u health adjustments matched with the candidate ROM match factors and death animations erased, including %u deaths and "
                "%u sound-board writes\n", number, deaths, written);
    std::printf("direct C++ entry left all eight health frame slots intact in %u cases\n", stack_checks);
    std::printf("Diagnostic caller, error code and depth matched for %u exhausted warning allocations\n", warning_errors);
    return deaths && written && stack_checks && warning_errors ? 0 : 2;
}

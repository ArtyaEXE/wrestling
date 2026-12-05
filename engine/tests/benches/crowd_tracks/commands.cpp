#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/animation_legacy.h"
#include "game/crowd_tracks.h"
#include "game/mproc.h"
#include "xlat/crowd_animation.inc"
#include "xlat/eq.h"
#include <array>
#include <string_view>
#include <vector>

namespace wwf::game {
bool register_progress_effects(const SymbolLookup &sym, std::string &error);
}

namespace {
using namespace wwf;
using namespace game;
using animation_abi::CrowdCallback;
using animation_abi::CrowdOpcode;
using Call = std::array<uint32_t, 6>;
constexpr uint32_t stack_marker = 0x6ac812e7;
std::vector<Call> *callbacks;

uint32_t command(CrowdOpcode opcode) { return 0x8000u | static_cast<unsigned>(opcode); }

bool no_cpu(const gsp_t &c)
{
    return !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls && !c.traps;
}

bool step_direct(gsp_t *c, uint32_t track)
{
    const auto sp = c->r[SP];
    c->r[A4] = 0x032000;
    wr_long(c, sp - 32, stack_marker);
    return advance_crowd_track(c, track) && c->r[SP] == sp && rd_long(c, sp - 32) == stack_marker && no_cpu(*c);
}

bool check_water_wakes(machine::Machine &m, uint32_t child, uint32_t object, bool direct)
{
    namespace D = eq::display;
    auto &c = m.cpu;
    const auto wake = m.symbol("MOVE_WATER"), sleeper = m.symbol("PRCLSP");
    constexpr uint32_t initial = 0x3100000, velocity = (initial - 0x2400000) / 15;
    const auto saved = load_process_locals(&c, child);
    if (saved.a8 != object || saved.a9 != velocity || process_wake_address(&c, child) != wake) return false;
    c.r[A13] = child;
    publish_process_locals(&c, saved);
    for (uint32_t tick = 1; tick <= 15; ++tick) {
        if (direct) {
            const auto *entry = gsp_native_find_entry(wake);
            if (!entry) return false;
            c.running_slice = GSP_DIRECT_TASK;
            c.pc = wake;
            entry->fn(&c);
            if (c.stop || !no_cpu(c)) return false;
        } else if (!gsp_run_until(&c, wake, sleeper)) {
            return false;
        }
        if (c.pc != sleeper || c.r[A0] != 1 || c.r[A7] != wake ||
            rd_long(&c, object + D::OXVAL) != initial - tick * velocity)
            return false;
    }
    return true;
}

int observe(gsp_t *c)
{
    callbacks->push_back({rd_long(c, c->r[SP]), c->r[A0], c->r[A4], c->r[A5], c->r[A14], gsp_get_st(c)});
    for (unsigned i = 0; i < 32; ++i) if (i != SP) c->r[i] = 0x315fa000 + i;
    return returns(c);
}

int check_shipped_props(machine::Machine &reference, machine::Machine &port, bool standalone)
{
    constexpr uint32_t owner = eq::mproc::PDATA + 0x70;
    const auto initial = reference.ram;
    struct Prop { const char *name; CrowdCallback callback; bool exhausted = false; };
    const Prop props[] = {
        {"START_WATER", CrowdCallback::start_water}, {"START_WATER", CrowdCallback::start_water, true},
        {"STOP_WATER", CrowdCallback::stop_water},
        {"KILL_WATER", CrowdCallback::kill_water}, {"URN_SOUND", CrowdCallback::urn_sound},
        {"WATER_SOUND", CrowdCallback::water_sound},
    };
    for (const auto player : {1u, 2u}) {
        for (const auto &[name, callback, exhausted] : props) {
            sound_bench::Output audio[2];
            for (auto *machine : {&reference, &port}) {
                const bool cpp = machine == &port;
                auto &c = machine->cpu;
                machine->ram = initial;
                game_ram_bytes = machine->ram.data();
                gsp_native_clear();
                gsp_reset(&c);
                c.trace = nullptr;
                gsp_set_st(&c, 0x30);
                c.r[SP] = eq::sys::STCKST;
                const auto sym = [&](const char *symbol) { return machine->symbol(symbol); };
                std::string error;
                const Symbols symbols{sym, error};
                bind_process_lists(symbols);
                initialize_process_lists(&c);
                if (exhausted) wr_long(&c, sym("FREE"), 0);
                sound_bench::prepare(*machine);
                audio[cpp].attach(*machine);
                if ((cpp || standalone) && (!register_crowd_tracks(sym, error) || !register_progress_effects(sym, error) ||
                                            !register_process_lifecycle(sym, error))) {
                    std::fprintf(stderr, "%s\n", error.c_str());
                    return 2;
                }
                const auto track = sym("CROWDDATA"), script = sym("SPRCSTR"), object = sym("OBJSTR");
                const auto active = sym("ACTIVE");
                if (callback == CrowdCallback::stop_water) {
                    c.r[A1] = eq::game::WATER_PID + player - 1;
                    c.r[A7] = sym("MOVE_WATER");
                    if (!create_process(&c) || !rd_long(&c, active)) return 2;
                }
                wr_word(&c, c.r[A13] + owner, player);
                wr_long(&c, object + eq::display::OXVAL, 0x3100000);
                c.r[A8] = object;
                c.r[A4] = track;
                c.r[A11] = 0xf75aa066;
                wr_long(&c, track, script);
                wr_word(&c, track + 32, 1);
                wr_word(&c, script, command(CrowdOpcode::code));
                const auto target = cpp && standalone ? static_cast<uint32_t>(callback) : sym(name);
                wr_long(&c, script + 16, target);
                wr_word(&c, script + 48, command(CrowdOpcode::end));
                std::array<uint32_t, A11 + 1> saved;
                std::copy_n(c.r, saved.size(), saved.begin());
                if (!(cpp && standalone ? step_direct(&c, track) : call(&c, sym("animate_back")))) {
                    std::fprintf(stderr, "%s (%s): %s\n", name, cpp ? "C++" : "reference", c.fault ? c.fault : "dispatch or stack mismatch");
                    return cpp ? 1 : 2;
                }
                if (cpp && standalone && gsp_native_find(target)->calls) {
                    std::fprintf(stderr, "%s used its machine registration in the standalone build\n", name);
                    return 1;
                }
                for (int reg : {A1,A2,A3,A6,A7,A8,A9,A10,A11}) {
                    if (c.r[reg] == saved[reg]) continue;
                    std::fprintf(stderr, "%s failed to preserve A%d across CANI_CODE\n", name, reg);
                    return cpp ? 1 : 2;
                }
                const bool new_mover = callback == CrowdCallback::start_water && !exhausted;
                const auto child = rd_long(&c, active);
                if ((child != 0) != new_mover ||
                    (new_mover && !check_water_wakes(*machine, child, object, cpp && standalone))) {
                    std::fprintf(stderr, "Water task result differed for player %u and %s\n", player, name);
                    return cpp ? 1 : 2;
                }
            }
            if (!machine_comparison::same(reference, port) || audio[0].writes != audio[1].writes) {
                std::fprintf(stderr, "%s player %u differed from the original\n", name, player);
                return 1;
            }
        }
    }
    std::printf("Five shipped crowd callbacks, two exhausted pools and 30 water wakes matched%s\n",
                standalone ? " with no CPU dispatch and the ROM table erased" : "");
    return 0;
}

bool erase_commands(machine::Machine &m)
{
    const auto table = m.symbol("__blk5#cani_commands"), end = m.symbol("__blk5#_CODE");
    if (end - table != std::size(animation_abi::crowd_commands) * 32 || !sound_bench::erase_sound_table(m, table, end))
        return false;
    for (const auto *name : {"__blk5#cani_commands", "__blk5#_goto", "__blk5#_rndwait", "__blk5#_END_ANIM",
                             "__blk5#_CODE", "__blk5#_RANDOM_REPEAT", "__blk5#_SHOULD_WE_WE_REPEAT",
                             "CROWD::__blk5#_CODE.after_a0", "URN_SOUND", "WATER_SOUND", "START_WATER", "STOP_WATER",
                             "KILL_WATER"})
        m.symbols.erase(name);
    return true;
}

bool rejects(machine::Machine &m, uint32_t opcode, uint32_t target, std::string_view reason)
{
    auto *c = &m.cpu;
    game_ram_bytes = m.ram.data();
    gsp_reset(c);
    gsp_set_st(c, 0x30);
    c->r[SP] = eq::sys::STCKST;
    const auto track = m.symbol("CROWDDATA"), script = m.symbol("SPRCSTR");
    wr_long(c, track, script);
    wr_word(c, track + 32, 1);
    wr_word(c, script, opcode);
    wr_long(c, script + 16, target);
    const auto sp = c->r[SP];
    const auto pc = opcode == command(CrowdOpcode::code) ? target : script;
    return !advance_crowd_track(c, track) && c->stop && c->fault && c->fault == reason &&
           c->fault_pc == pc && c->r[SP] == sp && no_cpu(*c);
}

int compare_commands(bool standalone)
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (standalone && (!erase_commands(b) || gsp_nmodules)) return 2;
    const auto track = a.symbol("SPRCSTR"), script = track + eq::mproc::SPRCSIZ, second = script + 256;
    unsigned cases = 0, calls = 0;
    for (unsigned kind = 0; kind < 9; ++kind) for (unsigned seed = 0; seed < 12; ++seed)
        for (unsigned duration : {0u, 1u, 2u, 0xffffu}) {
            std::vector<Call> logs[2];
            for (auto *m : {&a, &b}) {
                const bool direct = standalone && m == &b;
                auto &c = m->cpu;
                auto sym = [&](const char *s) { return m->symbol(s); };
                gsp_native_clear(); game_ram_bytes = m->ram.data();
                gsp_reset(&c);
                gsp_set_st(&c, kind == 8 ? 0x10 : seed & 1 ? 0xf0000030u : 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xabe00100u + i;
                c.r[A4] = track; c.r[SP] = eq::sys::STCKST;
                if (standalone) c.r[A8] = sym("OBJSTR");
                wr_long(&c, track, script); wr_word(&c, track + 32, duration);
                wr_long(&c, track + 48, sym("FLASH1"));
                wr_long(&c, track + 144, second); wr_word(&c, track + 176, seed % 5 - 1);
                m->hcount_seed = 0x123da5u * (seed + 1);
                wr_long(&c, sym("RAND"), 0xaf658782u + seed);
                uint32_t pos = script;
                auto word = [&](uint32_t value) { wr_word(&c, pos, value); pos += 16; };
                auto pointer = [&](uint32_t value) { wr_long(&c, pos, value); pos += 32; };
                if (kind == 1) { word(command(CrowdOpcode::go_to)); pointer(second); }
                if (kind == 2) { word(command(CrowdOpcode::random_wait)); word(5); }
                if (kind == 3 || kind == 8) word(command(CrowdOpcode::end));
                if (kind == 4 || kind == 7) {
                    word(command(CrowdOpcode::code));
                    pointer(standalone ? static_cast<uint32_t>(CrowdCallback::kill_water) : sym("SET_LOWER_VOL"));
                }
                if (kind == 5 || kind == 7) { word(command(CrowdOpcode::random_repeat)); word(3); }
                if (kind == 6) word(command(CrowdOpcode::next_repeat));
                word(3); pointer(sym("SECWND09")); word(command(CrowdOpcode::next_repeat)); word(command(CrowdOpcode::end));
                pos = second; word(8); pointer(sym("MVEBAR_R"));
                callbacks = &logs[m == &b];
                if (((m == &b || standalone) && !register_crowd_tracks(sym, error)) ||
                    (!standalone && !gsp_native_register(sym("SET_LOWER_VOL"), 1, observe, "record script callback"))) return 2;
                if (!(direct ? step_direct(&c, track) : call(&c, sym("animate_back")))) {
                    std::fprintf(stderr, "crowd command %u duration %u seed %u (%s): %s\n", kind, duration, seed,
                                 m == &a ? "reference" : "C++", c.fault ? c.fault : "dispatch or stack mismatch");
                    return m == &a ? 2 : 1;
                }
                if (m == &b && !direct && !gsp_native_find(sym("animate_back"))->calls) return 2;
            }
            if (logs[0] != logs[1] || !machine_comparison::same(a, b)) {
                std::fprintf(stderr, "crowd command %u duration %u seed %u flags %08x/%08x callbacks %zu/%zu\n",
                             kind, duration, seed, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu), logs[0].size(), logs[1].size());
                return 1;
            }
            const bool callback = !standalone && (kind == 4 || kind == 7) && duration == 1;
            if (logs[0].size() != unsigned(callback) ||
                (callback && logs[0][0][0] != a.symbol("CROWD::__blk5#_CODE.after_a0"))) return 2;
            calls += unsigned(logs[0].size()); ++cases;
        }
    if (standalone) {
        if (!rejects(b, 0x8006, 0, "unknown CANI command") ||
            !rejects(b, command(CrowdOpcode::code), a.symbol("SET_LOWER_VOL"), "unknown CANI_CODE callback")) {
            std::fputs("Standalone crowd decoder did not reject the unsupported opcode or callback\n", stderr);
            return 1;
        }
        std::printf("%u crowd command cases matched with ROM erased, both unsupported paths stopped without CPU\n", cases);
        return check_shipped_props(a, b, true);
    }
    for (auto *m : {&a, &b}) {
        auto &c = m->cpu;
        gsp_native_clear(); game_ram_bytes = m->ram.data(); gsp_set_st(&c, 0x30);
        c.r[A4] = track; c.r[SP] = eq::sys::STCKST;
        wr_long(&c, track, script); wr_word(&c, track + 32, 1); wr_word(&c, script, 0x8006);
        if (m == &b && !register_crowd_tracks([&](const char *s) { return m->symbol(s); }, error)) return 2;
        if (call(&c, m->symbol("animate_back")) || !c.stop) {
            std::fprintf(stderr, "out-of-table command returned without the original machine fault\n");
            return m == &a ? 2 : 1;
        }
    }
    if (a.cpu.fault_pc != b.cpu.fault_pc || !machine_comparison::same(a, b)) return 1;
    std::printf("%u crowd commands, %u callback stacks and one out-of-table target matched\n", cases, calls);
    return check_shipped_props(a, b, false);
}
} // namespace

int check_commands() { return compare_commands(false); }
int check_standalone_crowd_animation() { return compare_commands(true); }

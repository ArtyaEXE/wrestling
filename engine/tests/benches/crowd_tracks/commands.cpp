#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/crowd_tracks.h"
#include "game/mproc.h"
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
using Call = std::array<uint32_t, 6>;
std::vector<Call> *callbacks;
int observe(gsp_t *c)
{
    callbacks->push_back({rd_long(c, c->r[SP]), c->r[A0], c->r[A4], c->r[A5], c->r[A14], gsp_get_st(c)});
    for (unsigned i = 0; i < 32; ++i) if (i != SP) c->r[i] = 0x315fa000 + i;
    return returns(c);
}

int check_shipped_props(machine::Machine &reference, machine::Machine &port)
{
    constexpr uint32_t owner = eq::mproc::PDATA + 0x70;
    const auto initial = reference.ram;
    for (const auto player : {1u, 2u}) {
        for (const auto *name : {"START_WATER", "STOP_WATER", "KILL_WATER", "URN_SOUND", "WATER_SOUND"}) {
            sound_bench::Output audio[2];
            for (auto *machine : {&reference, &port}) {
                const bool cpp = machine == &port;
                auto &c = machine->cpu;
                machine->ram = initial;
                gsp_ram = machine->ram.data();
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
                sound_bench::prepare(*machine);
                audio[cpp].attach(*machine);
                if (cpp && (!register_crowd_tracks(sym, error) || !register_progress_effects(sym, error) ||
                            !register_process_lifecycle(sym, error))) {
                    std::fprintf(stderr, "%s\n", error.c_str());
                    return 2;
                }
                const auto track = sym("CROWDDATA"), script = sym("SPRCSTR"), object = sym("OBJSTR");
                const auto active = sym("ACTIVE");
                if (std::string_view(name) == "STOP_WATER") {
                    c.r[A1] = eq::game::WATER_PID + player - 1;
                    c.r[A7] = sym("MOVE_WATER");
                    if (!create_process(&c) || !rd_long(&c, active)) return 2;
                }
                wr_word(&c, c.r[A13] + owner, player);
                wr_long(&c, object + eq::display::OXVAL, 0x3100000);
                c.r[A8] = object;
                c.r[A4] = track;
                wr_long(&c, track, script);
                wr_word(&c, track + 32, 1);
                wr_word(&c, script, 0x8003); // CANI_CODE
                wr_long(&c, script + 16, sym(name));
                wr_word(&c, script + 48, 0x8002); // CANI_END_ANIM
                if (!call(&c, sym("animate_back"))) {
                    std::fprintf(stderr, "%s (%s): %s\n", name, cpp ? "C++" : "reference", c.fault);
                    return cpp ? 1 : 2;
                }
                if (cpp && (c.sync_dispatches != 1 || c.sync_calls != 1 || gsp_native_find(sym(name))->calls)) {
                    std::fprintf(stderr, "%s was dispatched by the virtual CPU\n", name);
                    return 1;
                }
                const bool new_mover = std::string_view(name) == "START_WATER";
                if ((rd_long(&c, active) != 0) != new_mover) return cpp ? 1 : 2;
            }
            if (!machine_comparison::same(reference, port) || audio[0].writes != audio[1].writes) {
                std::fprintf(stderr, "%s player %u differed from the original\n", name, player);
                return 1;
            }
        }
    }
    std::puts("Five shipped crowd callbacks matched for both players with direct C++ entry");
    return 0;
}
}

int check_commands()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto track = a.symbol("SPRCSTR"), script = track + eq::mproc::SPRCSIZ, second = script + 256;
    unsigned cases = 0, calls = 0;
    for (unsigned kind = 0; kind < 9; ++kind) for (unsigned seed = 0; seed < 12; ++seed)
        for (unsigned duration : {0u, 1u, 2u, 0xffffu}) {
            std::vector<Call> logs[2];
            for (auto *m : {&a, &b}) {
                auto &c = m->cpu;
                auto sym = [&](const char *s) { return m->symbol(s); };
                gsp_native_clear(); gsp_ram = m->ram.data();
                gsp_set_st(&c, kind == 8 ? 0x10 : seed & 1 ? 0xf0000030u : 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xabe00100u + i;
                c.r[A4] = track; c.r[SP] = eq::sys::STCKST;
                wr_long(&c, track, script); wr_word(&c, track + 32, duration);
                wr_long(&c, track + 48, sym("FLASH1"));
                wr_long(&c, track + 144, second); wr_word(&c, track + 176, seed % 5 - 1);
                m->hcount_seed = 0x123da5u * (seed + 1);
                wr_long(&c, sym("RAND"), 0xaf658782u + seed);
                uint32_t pos = script;
                auto word = [&](uint32_t value) { wr_word(&c, pos, value); pos += 16; };
                auto pointer = [&](uint32_t value) { wr_long(&c, pos, value); pos += 32; };
                if (kind == 1) { word(0x8000); pointer(second); }
                if (kind == 2) { word(0x8001); word(5); }
                if (kind == 3 || kind == 8) word(0x8002);
                if (kind == 4 || kind == 7) { word(0x8003); pointer(sym("SET_LOWER_VOL")); }
                if (kind == 5 || kind == 7) { word(0x8004); word(3); }
                if (kind == 6) word(0x8005);
                word(3); pointer(sym("SECWND09")); word(0x8005); word(0x8002);
                pos = second; word(8); pointer(sym("MVEBAR_R"));
                callbacks = &logs[m == &b];
                if ((m == &b && !register_crowd_tracks(sym, error)) ||
                    !gsp_native_register(sym("SET_LOWER_VOL"), 1, observe, "record script callback")) return 2;
                if (!call(&c, sym("animate_back"))) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(sym("animate_back"))->calls) return 2;
            }
            if (logs[0] != logs[1] || !machine_comparison::same(a, b)) {
                std::fprintf(stderr, "crowd command %u duration %u seed %u flags %08x/%08x callbacks %zu/%zu\n",
                             kind, duration, seed, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu), logs[0].size(), logs[1].size());
                return 1;
            }
            const bool callback = (kind == 4 || kind == 7) && duration == 1;
            if (logs[0].size() != unsigned(callback) ||
                (callback && logs[0][0][0] != a.symbol("CROWD::__blk5#_CODE.after_a0"))) return 2;
            calls += unsigned(logs[0].size()); ++cases;
        }
    for (auto *m : {&a, &b}) {
        auto &c = m->cpu;
        gsp_native_clear(); gsp_ram = m->ram.data(); gsp_set_st(&c, 0x30);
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
    return check_shipped_props(a, b);
}

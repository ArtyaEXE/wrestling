#include "game/game.h"
#include "game/arena_effects.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace wwf::game;

struct Caller {
    const char *entry;
    uint32_t marker;
    bool direct;
    const char *repeat_wake = nullptr;
};

struct Scenario {
    const Caller &caller;
    uint32_t seed, top, world_x, state;
};

struct Run {
    machine::Machine m;
    std::vector<int> sound;
    uint32_t sp, a12, sleeper, die, next;
    bool child = false;

    bool reset(const Scenario &test)
    {
        gsp_ram = m.ram.data();
        if (!m.load_state("ladder.state")) return false;
        sound.clear();
        m.user = &sound;
        m.sound_byte = [](void *p, int b) { static_cast<std::vector<int> *>(p)->push_back(b); };
        auto &c = m.cpu;
        auto sym = [&](const char *n) { return m.symbol(n); };
        c.st_rest &= ~GSP_ST_IE;
        c.r[A13] = rd_long(&c, sym("process_ptrs"));
        c.r[A12] = a12 = rd_long(&c, c.r[A13] + eq::mproc::PSPTR);
        c.r[A8] = rd_long(&c, sym("OBJLST"));
        c.r[A9] = sym("FLASH_TYPE_1"); // ANIMATE_OBJ takes its script here.
        sp = c.r[SP];
        sleeper = sym("PRCSLP");
        die = sym("SUCIDE");
        next = sym(test.caller.entry);
        child = false;
        m.hcount_seed = test.seed;
        wr_word(&c, sym("dirqcnt"), test.seed);
        wr_long(&c, sym("WORLDTLY"), test.top << 16);
        // Place the second random draw at the chosen absolute X using the original RNG.
        auto rng = rd_long(&c, sym("RAND"));
        if (test.top > 30) {
            // Rotate a single high bit through all positions to reach the off-screen branch.
            for (unsigned bit = 0; bit < 32; ++bit) {
                rng = 1u << bit;
                wr_long(&c, sym("RAND"), rng);
                m.hcount_seed = test.seed;
                c.r[A0] = 30 - test.top;
                if (!gsp_call(&c, sym("RNDRNG0"))) return false;
                if (static_cast<int32_t>(c.r[A0]) < 0) break;
                if (bit == 31) return false;
            }
            m.hcount_seed = test.seed;
            wr_long(&c, sym("RAND"), rng);
        }
        c.r[A0] = 30 - test.top;
        if (!gsp_call(&c, sym("RNDRNG0"))) return false;
        gsp_push(&c, c.r[A0]);
        c.r[A0] = 400;
        if (!gsp_call(&c, sym("RNDRNG0"))) return false;
        const auto x = c.r[A0];
        gsp_pop(&c);
        wr_long(&c, sym("RAND"), rng);
        m.hcount_seed = test.seed;
        wr_long(&c, sym("WORLDTLX"), (test.world_x - x) << 16);
        wr_word(&c, sym("GAMSTATE"), test.state);
        if (!c.r[A8] || !a12 || !next) std::fprintf(stderr, "object=%08x A12=%08x entry=%08x\n", c.r[A8], a12, next);
        return c.r[A8] && a12 && next;
    }

    bool advance(const Caller &caller, bool cpp)
    {
        auto &c = m.cpu;
        gsp_ram = m.ram.data();
        c.pc = next;
        c.budget = 100000;
        while (!c.stop && c.budget > 0) {
            if (cpp && caller.direct && c.pc == caller.marker) return false;
            if (c.pc == sleeper || c.pc == die || (!caller.direct && c.pc == caller.marker)) return true;
            const auto *module = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                [&](const auto &mod) { return mod.start <= c.pc && c.pc < mod.end; });
            if (module == gsp_modules + gsp_nmodules) break;
            module->fn(&c);
        }
        std::fprintf(stderr, "dispatch stopped at %08x (%s)\n", c.pc, c.fault ? c.fault : "budget");
        return false;
    }
};

bool compare(Run &original, Run &native, int registered, const Scenario &test)
{
    gsp_native_count = 0;
    if (!original.reset(test) || !native.reset(test)) return false;
    auto &a = original.m.cpu;
    auto &b = native.m.cpu;
    for (int tick = 0; tick < 300; ++tick) {
        gsp_native_count = 0;
        if (!original.advance(test.caller, false)) return false;
        gsp_native_count = registered;
        if (!native.advance(test.caller, true)) return false;
        const auto system_top = (original.sp - machine::kRamBase) / 8;
        const auto &ram = original.m.ram;
        const auto &cpp = native.m.ram;
        if (a.pc != b.pc || a.r[SP] != b.r[SP] ||
            !std::equal(a.r + A8, a.r + A14, b.r + A8) ||
            !std::equal(ram.begin(), ram.begin() + system_top - 1024, cpp.begin()) ||
            !std::equal(ram.begin() + system_top, ram.end(), cpp.begin() + system_top) ||
            original.sound != native.sound || original.m.hcount_seed != native.m.hcount_seed) {
            std::fprintf(stderr, "state mismatch at tick %d, PC %08x/%08x\n", tick, a.pc, b.pc);
            return false;
        }
        if (a.pc != original.sleeper) {
            if (!test.caller.direct) return original.child && a.pc == test.caller.marker && b.r[A7] == native.m.symbol("ANIBOBJ_B") && b.r[A12] == native.a12;
            const bool offscreen = test.top > 30 && original.m.symbol(test.caller.entry) == original.m.symbol("RANDOM_GAME_FLASHES");
            return original.child != offscreen && a.pc == original.die && b.r[A12] == native.a12;
        }
        gsp_ram = original.m.ram.data();
        original.next = gsp_pop(&a);
        gsp_ram = native.m.ram.data();
        native.next = gsp_pop(&b);
        if (a.r[A0] != b.r[A0] || original.next != native.next || b.r[SP] != native.sp) {
            std::fprintf(stderr, "sleep tick %d wake %08x/%08x delay %u/%u SP %08x/%08x\n", tick, original.next, native.next, a.r[A0], b.r[A0], b.r[SP], native.sp);
            return false;
        }
        if (original.next == 0xff9b16e0) {
            if (a.r[A0] != 1 || b.r[A12] + 32 != native.a12 ||
                rd_long(&b, b.r[A12]) != test.caller.marker) {
                std::fprintf(stderr, "child tick %d A12 %08x, marker %08x expected %08x\n", tick, b.r[A12], rd_long(&b,b.r[A12]), test.caller.marker);
                return false;
            }
            original.child = true;
            // FLASH_BIT_ANIM loops forever. After two laps, feed both machines the same
            // CANI_END from FLASH_TYPE_1 to exercise RETP with the real caller's marker.
            if (test.caller.marker == 0xff9c3ea0 && tick == 32) {
                for (Run *run : {&original, &native}) {
                    gsp_ram = run->m.ram.data();
                    auto &c = run->m.cpu;
                    wr_long(&c, c.r[A13] + eq::mproc::PDATA, run->m.symbol("FLASH_TYPE_2") - 16);
                }
            }
        } else if (original.child) {
            const auto wake = test.caller.repeat_wake ? std::string(test.caller.repeat_wake) : std::string("PROGRESS::") + test.caller.entry + ".wake";
            if (test.caller.repeat_wake && b.r[A0] != 20) return false;
            return test.caller.direct && b.r[A12] == native.a12 && native.next == native.m.symbol(wake);
        }
    }
    return false;
}

bool compare_explicit(Run &original, Run &candidate, int registered, const Scenario &test, ArenaWake start)
{
    gsp_native_count = 0;
    if (!original.reset(test) || !candidate.reset(test)) return false;
    const bool crowd = start == ArenaWake::crowd_wait;
    const auto kind = crowd ? FlashTrack::crowd : FlashTrack::match_or_ladder;
    auto &a = original.m.cpu;
    auto &b = candidate.m.cpu;
    const auto system_top = (original.sp - machine::kRamBase) / 8;
    const auto return_slot = (original.a12 - 32 - machine::kRamBase) / 8;
    if (return_slot >= system_top - 1024) return false;
    const auto &ram = original.m.ram;
    const auto &cpp = candidate.m.ram;
    const auto animation_wake = original.m.symbol("PROGRESS::ANIM_CROWD.wake");
    const auto crowd_wake = original.m.symbol("PROGRESS::DO_CROWD_FLASH.wake");
    bool animated = false;
    for (unsigned tick = 0; tick < 300; ++tick) {
        gsp_native_count = 0;
        if (!original.advance(test.caller, false)) return false;
        gsp_native_count = registered;
        gsp_ram = candidate.m.ram.data();
        b.pc = candidate.next;
        const auto task = read_process_task(&b);
        WalkCarryover walk;
        int result;
        if (tick == 0) result = run_arena_effect(&b, task, start, walk);
        else if (candidate.next == crowd_wake) result = run_arena_effect(&b, task, ArenaWake::crowd_show, walk);
        else result = tick_arena_track(&b, task, kind, walk);
        if (!finish_task_walk_carryover(&b, result, walk)) return false;
        const bool starts_camera = !tick && !crowd && a.pc == original.sleeper;
        const bool writes_track = starts_camera || (tick && (original.next == animation_wake || original.next == crowd_wake));
        if ((starts_camera && a.r[A3] != b.r[A3]) || (writes_track && a.r[A4] != b.r[A4])) return false;
        // The native continuation is its own wake. Only the original writes an animation return word.
        if (a.pc != b.pc || a.r[SP] != b.r[SP] || b.r[A12] != candidate.a12 ||
            !std::equal(ram.begin(), ram.begin() + return_slot, cpp.begin()) ||
            !std::equal(ram.begin() + return_slot + 4, ram.begin() + system_top - 1024, cpp.begin() + return_slot + 4) ||
            !std::equal(ram.begin() + system_top, ram.end(), cpp.begin() + system_top) ||
            original.sound != candidate.sound || original.m.hcount_seed != candidate.m.hcount_seed) {
            std::fprintf(stderr, "explicit flash mismatch at tick %u, PC %08x/%08x\n", tick, a.pc, b.pc);
            return false;
        }
        if (a.pc == original.die) return !crowd;
        if (a.pc != original.sleeper || a.r[A0] != b.r[A0]) return false;
        gsp_ram = original.m.ram.data();
        original.next = gsp_pop(&a);
        gsp_ram = candidate.m.ram.data();
        candidate.next = gsp_pop(&b);
        const auto expected_wake = original.next == animation_wake ? test.caller.marker : original.next;
        if (candidate.next != expected_wake) return false;
        if (crowd && animated && original.next == crowd_wake) return true;
        animated |= original.next == animation_wake;
    }
    return false;
}
} // namespace

int check_camera_flash()
{
    Run original, native;
    std::string error;
    if (!original.m.init("../../xlat", error) || !native.m.init("../../xlat", error)) return 2;
    if (!wwf::native::register_all([&](const char *name) { return native.m.symbol(name); }, error)) return 2;
    const int registered = gsp_native_count;
    const Caller callers[] = {
        {"RANDOM_GAME_FLASHES", 0xff9b0f20, true}, {"RANDOM_FLASHES", 0xff9b0f20, true},
        {"DO_CROWD_FLASH", 0xff9b1670, true}, {"DO_JASON_CROWD_MOVE", 0xff9b1f10, true},
        {"DO_TONY_CROWD_MOVE", 0xff9b2560, true}, {"DO_VOGEL_CROWD_MOVE", 0xff9b2c10, true},
        {"ANIMATE_OBJ", 0xff9c1670, false}, // TODO(anim_crowd): JSRP -> C++
        {"FLASH_THIS_BIT", 0xff9c3ea0, false}, // TODO(anim_crowd): JSRP -> C++
        {"FLASH_COMBO", native.m.symbol("LIFEBAR::DO_COMBO_FLASH_AGAIN.after_anim_crowd"), true,
         "LIFEBAR::DO_COMBO_FLASH_AGAIN.wake"}
    };
    unsigned cases = 0, explicit_cases = 0;
    for (const auto &caller : callers) {
        for (unsigned seed : {42u, 93u, 144u}) {
            for (unsigned top : {0u, 32u}) {
                for (unsigned x : {999u, 1000u, 1088u, 1089u}) {
                    for (unsigned state : {3u, 4u}) {
                        if (!caller.direct && (top || x != 1000 || state != 4)) continue;
                        if (!compare(original, native, registered, {caller, seed, top, x, state})) {
                            std::fprintf(stderr, "%s seed=%u top=%u x=%u state=%u\n", caller.entry, seed, top, x, state);
                            return 1;
                        }
                        ++cases;
                        const auto route = &caller - callers;
                        if (route >= 3) continue;
                        const ArenaWake phases[] = {ArenaWake::match_flash, ArenaWake::ladder_flash, ArenaWake::crowd_wait};
                        if (!compare_explicit(original, native, registered, {caller, seed, top, x, state}, phases[route])) {
                            std::fprintf(stderr, "%s direct seed=%u top=%u x=%u state=%u\n", caller.entry, seed, top, x, state);
                            return 1;
                        }
                        ++explicit_cases;
                    }
                }
            }
        }
    }
    std::printf("%u flash and legacy process returns matched at every sleep and exit\n", cases);
    std::printf("%u direct flash lifetimes matched frames, sound and object cleanup\n", explicit_cases);
    return 0;
}

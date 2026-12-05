#include "../cmos_fixture.h"
#include "../screen_process.h"
#include "game/button_wait.h"
#include "machine/machine.h"
#include <fstream>

namespace wwf::game {
bool register_attract_scenes(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace wwf::game;

template<class Sample> bool sample(std::fstream &stream, const Sample &value, bool record)
{
    if (record) return bool(stream.write(reinterpret_cast<const char *>(value.data()), sizeof(value)));
    Sample wanted{};
    return stream.read(reinterpret_cast<char *>(wanted.data()), sizeof(wanted)) && wanted == value;
}

uint32_t resume_address = 0;
int pause_at_sleep(gsp_t *c)
{
    resume_address = gsp_pop(c);
    c->pc = kGspBack;
    return 1;
}

template<class Values> uint64_t checksum(const Values &items)
{
    uint64_t hash = 14695981039346656037ull;
    for (auto item : items) hash = (hash ^ static_cast<uint32_t>(item)) * 1099511628211ull;
    return hash;
}

bool check_ticks(bool reference)
{
    std::fstream stream("button_wait_ticks.trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    machine::Machine board;
    std::string error;
    if (!stream || !board.init("../../xlat", error)) return false;
    const SymbolLookup sym = [&](const char *name) { return board.symbol(name); };
    const auto sleeper = sym("PRCSLP"), switches = sym("switches_cur");
    const auto saved_mute = sym("TEMP"), mute = sym("SOUNDSUP");
    std::vector<int> writes;
    board.user = &writes;
    board.sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };
    unsigned cases = 0;
    for (auto duration : {0u, 1u, 3u}) for (auto level : {0u, 1u, 255u, 256u, ~0u}) {
        for (auto suppressed : {0u, 1u, 0x8000u}) for (unsigned press : {0u, 1u, 3u}) for (unsigned player : {0u, 1u}) {
            if (!board.load_state("ladder.state")) return false;
            game_ram_bytes = board.ram.data();
            gsp_native_clear();
            if (!reference && !register_attract_scenes(sym, error)) return false;
            if (!gsp_native_register(sleeper, 1, pause_at_sleep, "observe button wait sleep")) return false;
            auto *c = &board.cpu;
            c->trace = nullptr;
            gsp_set_st(c, 0x30);
            c->r[A12] = c->r[SP] - 0x1200;
            const auto initial_stack = c->r[A12];
            cabinet_fixture::adjustment(c, eq::audit::ADJVOLUME, level);
            wr_word(c, mute, suppressed);
            wr_word(c, saved_mute, 0x1357);
            wr_word(c, sym("PSTATUS"), 0);
            writes.clear();
            const auto entry = sym("wait_on_butn");
            auto address = entry;
            for (unsigned tick = 0; address && tick <= 4; ++tick) {
                for (unsigned bank = 0; bank < 4; ++bank) wr_word(c, switches + 16 * bank, 0);
                if (press && tick == press) wr_word(c, switches + rd_word(c, sym("but_offs") + player * 16), 1);
                resume_address = 0;
                if (reference) {
                    if (!tick) {
                        c->r[A10] = duration;
                        push_process_return(c, kGspBack);
                    }
                    if (!gsp_run_until(c, address, kGspBack)) return false;
                } else {
                    if (!tick) {
                        if (!start_attract_button_wait(c, kGspBack, duration)) return false;
                    } else {
                        const auto *wake = gsp_native_find_entry(address);
                        if (!wake || !wake->fn(c)) return false;
                    }
                    if (c->pc == sleeper) pause_at_sleep(c);
                    if (c->pc != kGspBack) return false;
                }
                const auto finished = !resume_address;
                if (c->r[A12] != initial_stack - (finished ? 0 : 32) || c->traps) return false;
                const std::array<uint64_t, 9> observed{resume_address, c->r[A10], c->r[A8], c->r[A9], c->r[A11],
                    rd_word(c, mute), rd_word(c, saved_mute), checksum(board.cmos), checksum(writes)};
                if (!sample(stream, observed, reference)) {
                    std::fprintf(stderr, "button wait ticks=%u volume=%08x mute=%04x press=%u player=%u step=%u\n",
                                 duration, level, suppressed, press, player, tick);
                    return false;
                }
                address = resume_address;
            }
            ++cases;
        }
    }
    if (!reference) std::printf("%u button waits matched countdown, sound commands, mute and CMOS\n", cases);
    return true;
}

uint32_t active_waiter(screen_bench::Process &run, uint32_t parent)
{
    const auto wake = run.sym("ATTRACT::__blk215.lp.wake");
    for (auto slot = run.core.peek32(run.sym("ACTIVE")); slot; slot = run.core.peek32(slot)) {
        if (run.core.peek32(slot + eq::mproc::PWAKE) != wake) continue;
        const auto stack = run.core.peek32(slot + eq::mproc::PSPTR);
        if (run.core.peek32(stack) == parent) return slot;
    }
    return 0;
}

struct WaitRoute {
    const char *name, *continuation;
    unsigned timeout_frame = 8;
    bool match = false;
};

bool check_scene(bool reference, bool reverse, const WaitRoute &route)
{
    screen_bench::Process run;
    if (!run.init(!reference, true)) return false;
    const auto continuation = run.sym(route.continuation);
    const auto stem = std::string("button_wait_") + route.name;
    const auto original_state = stem + "_original.state", player_state = stem + "_player.state";
    if (!reverse) {
        unsigned frame = 0;
        for (; frame < 7000 && !active_waiter(run, continuation); ++frame) {
            ArcadeInput input{};
            if (route.match && frame >= 300 && frame < 305) input.player[0] = BTN_START;
            if (route.match) for (unsigned press : {720u, 870u, 1150u})
                if (frame >= press && frame < press + 5) input.player[0] = BTN_PUNCH;
            if (!run.core.step(input)) return false;
        }
        const auto slot = active_waiter(run, continuation);
        if (!slot || (!reference && run.core.used_virtual_cpu())) return false;
        // Keep the saved continuation selected by the real scene. Bring both outcomes
        // into a short replay by saving with eight ticks left.
        run.core.poke32(slot + eq::mproc::PA10, 8);
        if (!run.core.save_state(reference ? original_state : player_state)) return false;
    }

    const bool record = reference && !reverse;
    for (bool press : {false, true}) {
        if (!run.core.load_state(reverse ? player_state : original_state)) return false;
        std::fstream stream(stem + (press ? "_press.trace" : "_timeout.trace"),
                            std::ios::binary | (record ? std::ios::out : std::ios::in));
        if (!stream || !active_waiter(run, continuation)) return false;
        unsigned exit_frame = 0;
        for (unsigned frame = 1; frame <= 16; ++frame) {
            ArcadeInput input{};
            if (press && frame <= 5) input.player[0] = BTN_PUNCH;
            if (!run.core.step(input) || (!reference && run.core.used_virtual_cpu())) return false;
            if (!exit_frame && !active_waiter(run, continuation)) exit_frame = frame;
            const std::array<uint64_t, 2> tick{run.core.game_hash(), exit_frame};
            if (!sample(stream, tick, record)) {
                std::fprintf(stderr, "%s %s diverged on restored frame %u\n",
                             stem.c_str(), press ? "press" : "timeout", frame);
                return false;
            }
        }
        if (!exit_frame || (press ? exit_frame >= 8 : exit_frame != route.timeout_frame)) {
            std::fprintf(stderr, "%s press=%d exited on frame %u\n", stem.c_str(), press, exit_frame);
            return false;
        }
    }
    return true;
}

bool rejects_unknown_wait_return()
{
    screen_bench::Process run;
    if (!run.init(true, true) || !run.core.load_state("button_wait_scores_final_original.state")) return false;
    const auto parent = run.sym("ATTRACT::JUST_WAIT.after_wait_on_butn.4");
    const auto slot = active_waiter(run, parent);
    if (!slot) return false;
    run.core.poke32(slot + eq::mproc::PA10, 1);
    run.core.poke32(run.core.peek32(slot + eq::mproc::PSPTR), run.sym("PRCSLP"));
    return !run.core.step({}) && !run.core.used_virtual_cpu() &&
        run.core.error().find("invalid presentation task continuation") != std::string::npos;
}

struct IntroRoute {
    const char *name;
    bool match;
    unsigned number, press, belt;
    bool final = false;
};

bool check_intro(const IntroRoute &route, bool reference, bool reverse)
{
    using namespace eq::mproc;
    screen_bench::Process run;
    if (!run.init(!reference, true) || !run.restore(route.match ? "announce_match" : "DO_ROUNDS")) return false;
    const auto halt = run.sym("HALT"), start = run.sym("round_start_time"), clock = run.sym("PCNT");
    const auto enter = run.sym(route.match ? "LIFEBAR::__blk375.onscr_loop.wake" : "LIFEBAR::LOOP_ROUNDS_ON.wake");
    const auto exit = run.sym(route.match ? "LIFEBAR::__blk375.offscr_loop.wake" : "LIFEBAR::LOOP_ROUNDS_OFF.wake");
    const auto bell_wake = run.sym("DCSSOUND::ring_bell.wake1");
    const auto round_wake = run.sym("LIFEBAR::LOOP_ROUNDS_ON.wake");
    const auto active = run.sym("ACTIVE");
    if (!halt || !start || !clock || !enter || !exit || !bell_wake || !round_wake || !active) return false;

    // Keep the ladder's display and allocators, and run only the introduction and its children.
    run.core.poke32(active, run.parent);
    run.core.poke32(run.parent, route.match ? run.other : 0);
    if (route.match) {
        run.core.poke32(run.other, 0);
        run.word(run.other + PROCID, eq::game::PU_CHECK_PID);
        run.word(run.other + PTIME, 300);
        run.word(run.sym("PSTATUS"), 1);
    }
    run.word(halt, 1);
    run.word(run.sym(route.match ? "match_cnt" : "current_round"), route.number);
    run.word(run.sym("belt_type"), route.belt);
    if (route.final)
        run.core.poke32(run.sym("CURRENT_LADDER"), run.sym("LADDER") + (eq::progress_asm::FINAL_BATTLE - 1) * 32);

    const auto initial_clock = run.core.frame_count();
    const std::string name = std::string("intro_") + route.name;
    const bool record = reference && !reverse;
    std::fstream stream(name + ".trace", std::ios::binary | (record ? std::ios::out : std::ios::in));
    if (!stream) return false;
    constexpr unsigned frames = 152;
    using Sample = std::array<uint64_t, 9>;
    bool rang = false, showed_round = false;
    unsigned released = 0;
    auto tick = [&](unsigned frame) {
        ArcadeInput input{};
        if (route.press && frame >= route.press && frame < route.press + 5) input.player[0] = BTN_PUNCH;
        if (!run.core.step(input) || (!reference && run.core.used_virtual_cpu())) return false;
        uint32_t wake = 0;
        for (auto slot = run.core.peek32(active); slot; slot = run.core.peek32(slot)) {
            const auto current_wake = run.core.peek32(slot + PWAKE);
            if (slot == run.parent) wake = current_wake;
            if (current_wake == bell_wake) rang = true;
            if (current_wake == round_wake) showed_round = true;
        }
        const auto held = run.word(halt);
        const auto started = run.core.peek32(start);
        if (route.match && !held && !released) {
            const auto time = run.core.peek32(clock);
            if (started != time && started != time - 1) return false;
            released = frame;
        }
        const bool is_sliding = wake == enter || wake == exit;
        const Sample observed{run.core.game_hash(), wake, held, started,
            is_sliding ? run.core.peek32(run.parent + PA8) : 0,
            is_sliding ? run.core.peek32(run.parent + PA9) : 0,
            is_sliding ? run.core.peek32(run.parent + PA10) : 0,
            is_sliding ? run.core.peek32(run.parent + PA11) : 0,
            is_sliding ? run.core.peek32(run.parent + PSPTR) : 0};
        if (record) return sample(stream, observed, true);
        Sample expected{};
        if (!stream.read(reinterpret_cast<char *>(expected.data()), sizeof(expected))) return false;
        if (expected == observed) return true;
        std::fprintf(stderr, "%s frame %u at %08x\n", name.c_str(), frame, wake);
        for (size_t i = 0; i < observed.size(); ++i)
            if (observed[i] != expected[i]) std::fprintf(stderr, "  field %zu: %llx != %llx\n", i,
                static_cast<unsigned long long>(observed[i]), static_cast<unsigned long long>(expected[i]));
        return false;
    };

    const auto state_name = [&](bool original, const char *phase) {
        return name + (original ? "_original_" : "_native_") + phase + ".state";
    };
    const char *phases[] = {"enter", "exit"};
    if (!reverse) {
        bool saved[2]{};
        for (unsigned frame = 1; frame <= frames; ++frame) {
            if (!tick(frame)) return false;
            const auto wake = run.core.peek32(run.parent + PWAKE);
            for (unsigned phase = 0; phase < 2; ++phase) {
                if (saved[phase] || wake != (phase ? exit : enter)) continue;
                if (run.core.peek32(run.parent + PA10) != 12) continue;
                if (!run.core.save_state(state_name(reference, phases[phase]))) return false;
                saved[phase] = true;
            }
        }
        const bool expect_round = !route.final || !route.belt;
        const bool match_complete = run.core.peek32(start) && released && rang && showed_round == expect_round &&
                                    (!route.press || released < 120);
        if (!saved[0] || !saved[1] || (route.match && !match_complete)) {
            std::fprintf(stderr, "%s checkpoints enter=%d exit=%d round=%d bell=%d release=%u\n",
                         name.c_str(), saved[0], saved[1], showed_round, rang, released);
            return false;
        }
        if (reference) return true;
    }

    for (const auto *phase : phases) {
        if (!run.core.load_state(state_name(!reverse, phase))) return false;
        released = run.word(halt) ? 0 : 1;
        const auto saved_frame = static_cast<unsigned>(run.core.frame_count() - initial_clock);
        if (!saved_frame || saved_frame >= frames) return false;
        stream.seekg(std::streamoff(saved_frame) * sizeof(Sample));
        for (unsigned frame = saved_frame + 1; frame <= frames; ++frame) if (!tick(frame)) {
            std::fprintf(stderr, "restored phase %s saved at %u\n", phase, saved_frame);
            return false;
        }
    }
    return true;
}
} // namespace

bool check_standalone_button_wait(bool reference, bool reverse)
{
    if (!reverse && !check_ticks(reference)) return false;
    const WaitRoute routes[] = {{"scores", "ATTRACT::JUST_WAIT_I.after_wait_on_butn"},
        {"scores_final", "ATTRACT::JUST_WAIT.after_wait_on_butn.4", 10},
        {"dcs", "nobutn1", 10},
        {"match", "LIFEBAR::__blk375#skip_do_rounds.after_wait_on_butn", 8, true}};
    for (auto &route : routes) {
        if (!check_scene(reference, reverse, route)) {
            std::fprintf(stderr, "button wait snapshot failed in %s (%s)\n",
                         route.name, reference ? "reference" : "standalone");
            return false;
        }
    }
    if (!reference && !rejects_unknown_wait_return()) {
        std::fputs("Unknown button wait return was not rejected by the player\n", stderr);
        return false;
    }
    if (reference && reverse)
        std::puts("Both builds resumed both score waits, the logo and the match through presses and timeouts");
    const IntroRoute intros[] = {{"round_one", false, 1, 0, 0}, {"round_four", false, 4, 26, 0},
        {"match_nine", true, 9, 0, 0}, {"match_101", true, 101, 38, 0}, {"match_110", true, 110, 38, 0, true},
        {"match_999_world", true, 1000, 0, 1, true}};
    for (const auto &route : intros) {
        if (!check_intro(route, reference, reverse)) {
            std::fprintf(stderr, "%s introduction failed (%s%s)\n", route.name,
                         reference ? "reference" : "standalone", reverse ? " restoring" : "");
            return false;
        }
    }
    if (reference && reverse)
        std::puts("Six introductions matched frame state and sound, with entering and exiting snapshots restored both ways");
    return true;
}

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
            gsp_ram = board.ram.data();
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

bool check_scene(bool reference, bool reverse, bool match)
{
    screen_bench::Process run;
    if (!run.init(!reference, true)) return false;
    const auto continuation = run.sym(match ? "LIFEBAR::__blk375#skip_do_rounds.after_wait_on_butn" :
                                              "ATTRACT::JUST_WAIT_I.after_wait_on_butn");
    const auto stem = std::string(match ? "button_wait_match" : "button_wait_scores");
    const auto original_state = stem + "_original.state", player_state = stem + "_player.state";
    if (!reverse) {
        unsigned frame = 0;
        for (; frame < 2500 && !active_waiter(run, continuation); ++frame) {
            ArcadeInput input{};
            if (match && frame >= 300 && frame < 305) input.player[0] = BTN_START;
            if (match) for (unsigned press : {720u, 870u, 1150u})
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
        if (!exit_frame || (press ? exit_frame >= 8 : exit_frame != 8)) {
            std::fprintf(stderr, "%s press=%d exited on frame %u\n", stem.c_str(), press, exit_frame);
            return false;
        }
    }
    return true;
}
} // namespace

bool check_standalone_button_wait(bool reference, bool reverse)
{
    if (!reverse && !check_ticks(reference)) return false;
    for (bool match : {false, true}) {
        if (!check_scene(reference, reverse, match)) {
            std::fprintf(stderr, "button wait snapshot failed in %s (%s)\n",
                         match ? "match" : "scores", reference ? "reference" : "standalone");
            return false;
        }
    }
    if (reference && reverse) std::puts("Both builds resumed the score and match waits through presses and timeouts");
    return true;
}

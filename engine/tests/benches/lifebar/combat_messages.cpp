#include "../screen_process.h"
#include "../machine_compare.h"
#include "game/lifebar.h"
#include "machine/machine.h"
#include <fstream>
#include <string>
#include <string_view>

namespace {
using namespace wwf;
using namespace wwf::game;
namespace D = eq::display;
namespace L = eq::lifebar_asm;
namespace P = eq::plyr;
namespace M = eq::mproc;
namespace G = eq::game;

template<class Iterator> uint64_t signature(Iterator start, Iterator end)
{
    uint64_t hash = 14695981039346656037ull;
    for (; start != end; ++start) hash = (hash ^ static_cast<uint32_t>(*start)) * 1099511628211ull;
    return hash;
}

template<class Range> uint64_t signature(const Range &range) { return signature(range.begin(), range.end()); }

template<class Tick> bool sample(std::fstream &trace, const Tick &tick, bool record)
{
    if (record) return bool(trace.write(reinterpret_cast<const char *>(tick.data()), sizeof tick));
    Tick wanted{};
    return trace.read(reinterpret_cast<char *>(wanted.data()), sizeof wanted) && wanted == tick;
}

// The entry is synchronous. Inspect the created task and the full board state after return.
bool sync_case(machine::Machine &board, std::fstream &trace, bool reference, unsigned side, unsigned count,
               bool rumble, bool busy, bool broken, bool reversal)
{
    if (!board.load_state("ladder.state")) return false;
    auto *c = &board.cpu;
    game_ram_bytes = board.ram.data();
    gsp_native_clear();
    const SymbolLookup sym = [&](const char *name) { return board.symbol(name); };
    std::string error;
    if (!reference && !register_combat_messages(sym, error)) return false;
    const auto fighter = sym("PRCSTR"), watcher = fighter + M::PRCSIZ;
    const auto free = fighter + 2 * M::PRCSIZ;
    c->r[A13] = c->r[A8] = fighter;
    c->r[A9] = 0x1234;
    c->r[A10] = 0x5678;
    c->r[A11] = 0x9abc;
    c->r[SP] = eq::sys::STCKST;
    c->r[A12] = fighter + M::PRCSIZ - 32;
    gsp_set_st(c, 0x30);
    wr_long(c, sym("ACTIVE"), fighter);
    wr_long(c, fighter, watcher);
    wr_long(c, watcher, 0);
    wr_word(c, watcher + M::PROCID, G::FLASH_COMBO_PID + (rumble ? 0 : side));
    wr_long(c, sym("FREE"), free);
    wr_long(c, free, 0);
    wr_word(c, fighter + P::PLYR_SIDE, side);
    wr_word(c, fighter + P::PLYRNUM, side);
    wr_word(c, fighter + P::COMBO_COUNT, count);
    wr_word(c, fighter + P::COMBO_START, 0x325);
    wr_long(c, fighter + P::STATUS_FLAGS, broken ? 1u << P::B_COMBO_BROKEN : 0);
    wr_word(c, sym("royal_rumble"), rumble);
    wr_word(c, sym("combo_audit_done"), 0);
    wr_long(c, sym("MESSAGE_FLAGS"), busy ? 1u << ((side ^ 1) * 16) : 0);
    for (unsigned player : {0u, 1u}) {
        const auto sprite = sym("OBJSTR") + player * D::OBSIZ;
        wr_long(c, sym("meter_data") + player * L::MD_SIZE + L::MD_COMBO, sprite);
        wr_word(c, sym("life_data") + player * L::PLT_SIZE + L::PLT_COMBO_SIZE, 12);
        wr_word(c, sym("COMBO_FLASH_FLAG") + 16 * player, 1);
    }
    std::vector<int> commands;
    board.user = &commands;
    board.sound_byte = [](void *user, int command) { static_cast<std::vector<int> *>(user)->push_back(command); };
    const auto address = sym(reversal ? "DO_REVERSAL_MESS" : "DO_COMBO_MESS");
    if (reference) {
        if (!gsp_call(c, address)) return false;
    } else {
        const auto *entry = gsp_native_find_entry(address);
        if (!entry) return false;
        const auto running = c->running_slice;
        c->running_slice = GSP_DIRECT_TASK;
        gsp_push(c, kGspBack);
        if (!entry->fn(c) || c->pc != kGspBack || c->stop || c->traps || c->sync_dispatches || c->sync_calls ||
            c->frame_dispatches) return false;
        c->running_slice = running;
    }
    board.user = nullptr;
    board.sound_byte = nullptr;
    const auto end = (eq::sys::STCKST - machine::kRamBase) / 8 - 512;
    const auto ram = machine_comparison::ram_image(board);
    const std::array<uint64_t, 5> tick{signature(ram.begin(), ram.begin() + end), signature(board.cmos),
        signature(board.colram), signature(commands), c->r[SP]};
    if (sample(trace, tick, reference)) return true;
    std::fprintf(stderr, "%s side=%u count=%u rumble=%d busy=%d broken=%d\n",
                 reversal ? "reversal" : "combo", side, count, rumble, busy, broken);
    return false;
}

bool check_sync_events(bool reference)
{
    machine::Machine board;
    std::string error;
    std::fstream trace("combat_event_calls.trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    if (!trace || !board.init("../../xlat", error)) return false;
    for (unsigned side : {0u, 1u}) {
        if (!sync_case(board, trace, reference, side, 0, false, false, false, true)) return false;
        for (auto count : {0u, 2u, 3u, 6u, 7u, 11u, 14u}) {
            for (bool rumble : {false, true}) for (bool busy : {false, true}) for (bool broken : {false, true}) {
                if (!sync_case(board, trace, reference, side, count, rumble, busy, broken, false)) return false;
            }
        }
    }
    if (!reference) std::puts("114 combo and reversal calls matched child arguments, awards, audit, sound and meter state");
    return true;
}

struct Scene {
    const char *name, *entry;
    unsigned side, number, frames;
    bool occupied, no_debris, repeat;
    bool draws;
    const char *snapshot_wake;
    bool names_enabled = true;
};

std::optional<uint32_t> snapshot_move_name(const std::string &path, uint32_t process)
{
    machine::Machine board;
    std::string error;
    auto *const previous_ram = game_ram_bytes;
    const bool loaded = board.init("../../xlat", error) && board.load_state(path);
    game_ram_bytes = previous_ram;
    if (!loaded) return std::nullopt;
    const auto stack = gsp_read(&board.cpu, process + M::PSPTR, 32);
    return gsp_read(&board.cpu, stack, 32);
}

bool check_scene(const Scene &scene, bool reference, bool reverse)
{
    screen_bench::Process run;
    if (!run.init(!reference, true) || !run.restore(scene.entry)) return false;
    const auto checkpoint = scene.snapshot_wake ? run.sym(scene.snapshot_wake) : 0;
    const auto active = run.sym("ACTIVE"), slide = run.sym("LIFEBAR::MOVE_IT_ON.wake1");
    const auto fighter = run.sym("SPRCSTR") + 6 * M::SPRCSIZ;
    const std::string_view entry = scene.entry;
    const auto first = entry == "FIRSTATT_MESS";
    const auto side_bit = (scene.side ^ 1) * 16;
    run.core.poke32(active, run.parent);
    run.core.poke32(run.parent, 0);
    run.word(fighter + P::PLYR_SIDE, scene.side);
    run.word(fighter + P::PLYRNUM, scene.side);
    run.word(fighter + P::RISK, 0);
    run.word(run.sym("PSTATUS"), 3);
    run.word(run.sym("no_debris"), scene.no_debris);
    run.word(run.sym("reduce_bog"), scene.no_debris);
    run.word(run.sym("DAM_MULT"), 4);
    run.core.poke32(run.sym("p1powerup_request") + scene.side * 32, scene.names_enabled ? G::MOVE_NAMES_ON : 0);
    run.core.poke32(run.sym("MESSAGE_FLAGS"), scene.occupied ? 1u << side_bit : 0);
    const auto shown = run.sym("message_flag");
    run.core.poke32(shown, scene.repeat && scene.number < 32 ? 1u << (scene.number & 31) : 0);
    run.core.poke32(shown + 32, scene.repeat && scene.number >= 32 ? 1u << (scene.number & 31) : 0);
    run.core.poke32(run.parent + M::PA8, fighter);
    run.core.poke32(run.parent + M::PA9, scene.side);
    run.core.poke32(run.parent + M::PA10, first ? fighter : scene.number);
    run.core.poke32(run.parent + M::PA11, 0);
    constexpr uint32_t stack_marker = 0x7b616d65;
    if (checkpoint)
        run.core.poke32(run.core.peek32(run.parent + M::PSPTR) - 32, stack_marker);

    const bool record = reference && !reverse;
    const std::string prefix = std::string("combat_event_") + scene.name;
    std::fstream trace(prefix + ".trace", std::ios::binary | (record ? std::ios::out : std::ios::in));
    if (!trace || !active || !slide || (scene.snapshot_wake && !checkpoint)) return false;
    const auto start = run.core.frame_count();
    bool seen_plate = false;
    auto tick = [&](unsigned frame) {
        if (!run.core.step({}) || (!reference && run.core.used_virtual_cpu())) return false;
        for (auto slot = run.core.peek32(active); slot; slot = run.core.peek32(slot))
            seen_plate |= run.core.peek32(slot + M::PWAKE) == slide;
        const auto wake = run.core.peek32(run.parent + M::PWAKE);
        const auto stack = run.core.peek32(run.parent + M::PSPTR);
        const std::array<uint64_t, 3> observed{run.core.game_hash(), wake, stack};
        if (sample(trace, observed, record)) return true;
        std::fprintf(stderr, "%s diverged at frame %u, parent wake %08x\n", scene.name, frame, wake);
        return false;
    };
    const auto original = prefix + "_original.state", standalone = prefix + "_standalone.state";
    if (!reverse) {
        bool saved = false;
        for (unsigned frame = 1; frame <= scene.frames; ++frame) {
            if (!tick(frame)) return false;
            if (!saved && checkpoint && frame >= 4 && run.core.peek32(run.parent + M::PWAKE) == checkpoint) {
                const auto stack = run.core.peek32(run.parent + M::PSPTR);
                if (!reference && run.core.peek32(stack) != stack_marker) return false;
                saved = run.core.save_state(reference ? original : standalone);
                if (!saved) return false;
            }
        }
        if ((checkpoint && !saved) || seen_plate != scene.draws) return false;
        if (reference || !checkpoint) return true;
        const auto expected = snapshot_move_name(original, run.parent);
        if (!expected || expected != snapshot_move_name(standalone, run.parent)) {
            std::fprintf(stderr, "%s serialized a different follow-up name\n", scene.name);
            return false;
        }
    }
    if (!checkpoint) return true;
    if (!run.core.load_state(reverse ? standalone : original)) return false;
    const auto frame = static_cast<unsigned>(run.core.frame_count() - start);
    if (!frame || frame >= scene.frames) return false;
    trace.seekg(std::streamoff(frame) * 3 * sizeof(uint64_t));
    for (unsigned i = frame + 1; i <= scene.frames; ++i) if (!tick(i)) return false;
    return true;
}
} // namespace

bool check_standalone_combat_messages(bool reference, bool reverse)
{
    if (!reverse && !check_sync_events(reference)) return false;
    const Scene scenes[] = {
        {"first_attack", "FIRSTATT_MESS", 0, 0, 156, false, false, false, true, "LIFEBAR::__blk375.common.wake"},
        {"risk_then_name", "BONUS_MESS", 1, 33, 205, false, false, false, true, "LIFEBAR::__blk375.inhere.wake"},
        {"taunt", "BONUS_MESS", 0, UINT32_MAX, 155, false, false, false, true, "LIFEBAR::__blk375.tag.wake"},
        {"risk_busy", "BONUS_MESS", 1, 33, 12, true, false, false, false, nullptr},
        {"repeat_move_name", "MOVE_NAME_ANNC", 1, 10, 12, false, false, true, false, nullptr},
        {"disabled_move_name", "MOVE_NAME_ANNC", 0, 7, 12, false, false, false, false, nullptr, false},
        {"reduced_move_name", "MOVE_NAME_ANNC", 0, 7, 12, false, true, false, false, nullptr},
        {"second_wind_bypass", "MOVE_NAME_ANNC", 0, 41, 115, false, true, true, true, nullptr},
        {"reversal_shown", "CREATE_REVERSAL_MESS", 1, 0, 110, false, false, false, true, nullptr},
        {"reversal_busy", "CREATE_REVERSAL_MESS", 0, 0, 12, true, false, false, false, nullptr},
    };
    for (const auto &scene : scenes) {
        if (check_scene(scene, reference, reverse)) continue;
        std::fprintf(stderr, "%s failed on %s%s\n", scene.name, reference ? "reference" : "standalone",
                     reverse ? " restore" : "");
        return false;
    }
    if (reference && reverse) std::puts("Ten combat announcement routes matched; active first-attack, risk and taunt snapshots resumed both ways");
    return true;
}

#include "game/crowd_tracks.h"
#include "game/mproc.h"
#include "machine/machine.h"
#include "xlat/crowd_animation.inc"
#include "xlat/eq.h"
#include <cstdio>

namespace wwf::game {
bool register_crowd_animation(const SymbolLookup &sym, std::string &error);
bool register_bonus_message(const SymbolLookup &sym, std::string &error);
bool register_pin_prompt(const SymbolLookup &sym, std::string &error);
}

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::mproc;
constexpr uint32_t marker = 0x412f7020;
constexpr auto snapshot = "crowd_continuations.state";
constexpr auto pause_snapshot = "crowd_wind_pause.state";

bool no_cpu(const gsp_t &c)
{
    return !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls && !c.traps;
}

bool store_sleep(machine::Machine &m, uint32_t owner, uint32_t wake, uint32_t ticks)
{
    auto &c = m.cpu;
    auto *slot = m.process_slot(owner);
    if (!slot || c.stop || c.pc != m.symbol("PRCSLP") || c.r[A0] != ticks || gsp_pop(&c) != wake || !no_cpu(c))
        return false;
    slot->context = {c.r[A12], c.r[A11], c.r[A10], c.r[A9], c.r[A8], wake};
    slot->ticks = static_cast<uint16_t>(ticks);
    return true;
}

bool wake_task(machine::Machine &m, uint32_t owner)
{
    auto &c = m.cpu;
    game_ram_bytes = m.ram.data();
    const auto context = m.process_slot(owner)->context;
    const auto *entry = gsp_native_find_entry(context.wake);
    if (!entry) return false;
    c.r[A8] = context.a8;
    c.r[A9] = context.a9;
    c.r[A10] = context.a10;
    c.r[A11] = context.a11;
    c.r[A12] = context.stack;
    c.r[A13] = owner;
    c.r[SP] = eq::sys::STCKST;
    c.pc = context.wake;
    gsp_set_st(&c, 0x30);
    return entry->fn(&c) && no_cpu(c);
}

bool arm(machine::Machine &m, uint32_t owner, CrowdContinuation pending, uint32_t duration)
{
    auto &c = m.cpu;
    game_ram_bytes = m.ram.data();
    const auto track = owner + P::PDATA, script = m.symbol("ram_lst");
    c.r[A13] = owner;
    c.r[A8] = m.symbol("OBJSTR");
    c.r[A12] = owner + P::PRCSIZ;
    c.r[SP] = eq::sys::STCKST;
    gsp_set_st(&c, 0x30);
    wr_long(&c, c.r[A12] - 32, marker);
    wr_long(&c, c.r[A12] - 64, marker);
    wr_long(&c, track, script);
    wr_word(&c, track + 32, duration);
    wr_word(&c, script, 0x8002); // CANI_END
    if (!start_crowd_animation(&c, pending.exit, pending.argument) ||
        !store_sleep(m, owner, m.symbol("PROGRESS::ANIM_CROWD.wake"), 1)) return false;
    const auto *slot = m.process_slot(owner);
    return slot->crowd_continuation && slot->crowd_continuation->exit == pending.exit &&
           slot->crowd_continuation->argument == pending.argument &&
           rd_long(&c, slot->context.stack) == marker &&
           (!pending.argument || rd_long(&c, slot->context.stack + 32) == marker);
}

std::optional<uint32_t> saved_argument(CrowdExit exit)
{
    if (exit == CrowdExit::pin_flash || exit == CrowdExit::second_wind ||
        exit == CrowdExit::timeout_banner || exit == CrowdExit::disqual_banner) return 1;
    return std::nullopt;
}

bool check_board_image(machine::Machine &m)
{
    const auto first = m.symbol("PRCSTR");
    const auto wake = m.symbol("PROGRESS::ANIM_CROWD.wake");
    auto owner = first;
    for (const auto &entry : animation_abi::crowd_returns) {
        if (!arm(m, owner, {entry.exit, saved_argument(entry.exit)}, 2)) return false;
        owner += P::PRCSIZ;
    }
    const auto arena = owner;
    for (const auto exit : {CrowdExit::camera_flash, CrowdExit::crowd_flash}) {
        m.process_slot(owner)->context = {owner + P::PRCSIZ, 0, 0, 0, 0, legacy_crowd_return(exit)};
        wr_long(&m.cpu, owner + P::PRCSIZ - 32, marker);
        owner += P::PRCSIZ;
    }
    if (!m.save_state(snapshot) || !m.load_state(snapshot)) return false;
    game_ram_bytes = m.ram.data();
    owner = first;
    for (const auto &entry : animation_abi::crowd_returns) {
        auto *slot = m.process_slot(owner);
        const auto stack = slot->context.stack;
        if (slot->crowd_continuation || rd_long(&m.cpu, stack) != entry.address ||
            (saved_argument(entry.exit) && rd_long(&m.cpu, stack + 32) != 1)) return false;
        if (entry.exit != CrowdExit::camera_flash && entry.exit != CrowdExit::crowd_flash) {
            if (!wake_task(m, owner) || !store_sleep(m, owner, wake, 1) || !slot->crowd_continuation ||
                slot->crowd_continuation->exit != entry.exit) return false;
            wr_long(&m.cpu, stack, marker);
            if (slot->crowd_continuation->argument != saved_argument(entry.exit)) return false;
        }
        owner += P::PRCSIZ;
    }
    owner = arena;
    for (const auto exit : {CrowdExit::camera_flash, CrowdExit::crowd_flash}) {
        const auto &context = m.process_slot(owner)->context;
        if (context.wake != wake || context.stack != owner + P::PRCSIZ - 32 ||
            rd_long(&m.cpu, context.stack) != legacy_crowd_return(exit)) return false;
        owner += P::PRCSIZ;
    }
    return true;
}

bool check_completion(machine::Machine &m, CrowdExit exit, bool reload)
{
    const auto owner = m.symbol("PRCSTR");
    const auto death = m.symbol("SUCIDE");
    if (!arm(m, owner, {exit, saved_argument(exit)}, 1)) return false;
    if (reload && (!m.save_state(snapshot) || !m.load_state(snapshot))) return false;
    auto *slot = m.process_slot(owner);
    auto &c = m.cpu;
    if (!wake_task(m, owner) || c.stop) return false;
    if (exit == CrowdExit::second_wind) {
        const auto wake = m.symbol("LIFEBAR::__blk233.flsh.wake");
        if (!slot->crowd_continuation || slot->crowd_continuation->exit != CrowdExit::wind_pause ||
            slot->crowd_continuation->argument != 1 || !store_sleep(m, owner, wake, 2)) return false;
        if (reload) {
            if (!m.save_state(pause_snapshot) || !m.load_state(pause_snapshot)) return false;
            game_ram_bytes = m.ram.data();
            if (slot->crowd_continuation || rd_long(&c, slot->context.stack) != 1) return false;
        } else if (rd_long(&c, slot->context.stack) != marker) {
            return false;
        }
        slot->context.a9 = 0xf051;
        if (!wake_task(m, owner) || c.stop) return false;
    }
    return c.pc == death && c.r[A12] == owner + P::PRCSIZ && !slot->crowd_continuation;
}
} // namespace

int check_standalone_crowd_continuations()
{
    machine::Machine m;
    std::string error;
    if (gsp_nmodules || !m.init("../../xlat", error)) return 2;
    gsp_native_clear();
    const auto sym = [&](const char *name) { return m.symbol(name); };
    if (!register_crowd_animation(sym, error) || !register_bonus_message(sym, error) ||
        !register_pin_prompt(sym, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    if (!check_board_image(m)) {
        std::fputs("ANIM_CROWD did not project or import its board continuations\n", stderr);
        return 1;
    }
    for (bool reload : {false, true}) {
        for (auto exit : {CrowdExit::pin_flash, CrowdExit::second_wind, CrowdExit::score_shadow, CrowdExit::prop}) {
            if (check_completion(m, exit, reload)) continue;
            std::fprintf(stderr, "ANIM_CROWD did not complete %08x with reload=%u\n", legacy_crowd_return(exit), unsigned(reload));
            return 1;
        }
    }
    const auto owner = sym("PRCSTR");
    if (!arm(m, owner, {CrowdExit::prop, std::nullopt}, 1) ||
        !try_restart_process(&m.cpu, owner, 0, sym("MOVE_WATER"), {}) ||
        m.process_slot(owner)->crowd_continuation) {
        std::fputs("Reused process slot retained its crowd continuation\n", stderr);
        return 1;
    }
    if (!arm(m, owner, {CrowdExit::prop, std::nullopt}, 1)) return 2;
    m.process_slot(owner)->crowd_continuation.reset();
    if (!wake_task(m, owner) || !m.cpu.stop || m.cpu.fault_pc != marker) {
        std::fputs("ANIM_CROWD accepted an unknown board return\n", stderr);
        return 1;
    }
    std::remove(snapshot);
    std::remove(pause_snapshot);
    std::printf("%zu crowd continuations and two direct arena tracks preserved on disk; four endings matched after restore\n",
                std::size(animation_abi::crowd_returns));
    return 0;
}

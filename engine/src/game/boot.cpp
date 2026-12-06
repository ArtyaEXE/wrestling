// The free-play edition's cold start (game/boot.h): the game data setup both players run, moved out
// of the reference's Core::Impl. The board's reset vector, diagnostic screens and service switches
// belong to the arcade boot, which only the reference's front-end has.
#include "game/boot.h"

#include "core.h"
#include "cmos_settings.h"
#include "game/announcer_queue.h"
#include "game/display.h"
#include "game/execution.h"
#include "game/game.h"
#include "game/mproc.h"
#include "game/processor_state.h"
#include "game/ram_access.h"
#include "game/state_access.h"
#include "game/state_bind.h"
#include "machine/machine.h"
#include "native/interface.h"
#include "xlat/eq.h"

#include <cstdio>

namespace wwf::game {

int free_player_entry(gsp_t *c)
{
    auto &m = *machine::machine_of(c);
    if (!m.skip_selftest || !m.free_play) return 0;
    push_word(c, c->r[A0]);
    push_word(c, c->r[A1]);
    if (!call(c, symbol(m, "update_credit_msg"))) return 1;
    c->r[A1] = pop_word(c);
    c->r[A0] = pop_word(c);
    return returns(c);
}

namespace {

// Cold start of the free-play edition. Both execution backends use the same game data setup.
bool start_free_play(Core &core, machine::Machine &m, bool natives, unsigned dip_on, std::string &error,
                     native::SymbolLookup lookup)
{
    namespace S = eq::sys;
    namespace G = eq::game;
    auto *c = &m.cpu;
    const Symbols sym{lookup, error};
    const auto write_long = [&](const char *name, uint32_t value) {
        if (const auto address = sym(name)) wr_long(c, address, value);
    };
    const auto write_word = [&](const char *name, uint32_t value) {
        if (const auto address = sym(name)) wr_word(c, address, value);
    };
    const auto run = [&](const char *name) {
        const auto address = sym(name);
        if (!address || !error.empty()) return false;
        if (call(c, address)) return true;
        char pc[16];
        std::snprintf(pc, sizeof pc, "%08X", c->fault_pc);
        error = std::string("free-play startup at ") + name + " (PC " + pc + "): " +
                (c->fault ? c->fault : "machine stopped");
        return false;
    };
    set_status(c, 0x30);  // signed words and unsigned longs, interrupts disabled during setup
    set_stack_pointer(c, S::STCKST);
    // The game still reads these addresses when sampling controls and sending sound.
    const auto bind_ports = [&] {
        for (const auto &[name, value] : {
                 std::pair{"_coin_addr", S::COINS}, {"_switch_addr", S::SWITCH}, {"_switch2_addr", S::SWITCH2},
                 {"_watchdog_addr", S::WATCHDOG}, {"_dipswitch_addr", S::DIPSWITCH}, {"_sound_addr", S::SOUND},
                 {"_soundirq_addr", S::SOUNDIRQ}, {"_coin_counter_addr", S::COIN_COUNTERS}})
            write_long(name, value);
    };
    bind_ports();
    constexpr uint32_t serial = 123456;  // identity provided by Machine's arcade PIC
    write_long("_serial_number", serial);
    if (natives) {
        if (!initialize_free_play_cmos(core, c->r[A1], error)) return false;
        set_result_flags(c, 0);
        c->c = 0;
    } else {
        if (!run("CMOS_VAL")) return false;
        if (!c->z) {
            c->r[A0] = 0;
            if (!run("FAC_SET") || !run("CLR_AUD") || !run("CMOS_VAL")) return false;
            if (!c->z) {
                error = "free-play startup: factory adjustments did not validate";
                return false;
            }
        }
    }
    // Selection, Start and Continue all read this adjustment. The free-play edition owns it.
    if (!cmos_set_adjust(core, eq::audit::ADJFREPL, 1, error)) return false;

    // MAIN::init_all clears the CMOS routines' scratch data before building the game's lists.
    constexpr size_t scratch_bytes = (0x18000 - 20) * sizeof(uint32_t);
    static_assert(scratch_bytes <= machine::kRamBytes);
    std::fill_n(m.ram.begin(), scratch_bytes, uint8_t{0});
    restore_state(m);
    bind_ports();
    write_long("_serial_number", serial);
    if (natives) {
        if (!initialize_ring_lines(c, sym)) return false;
    } else if (!run("set_up_line_tables")) return false;
    write_long("_clk_rd", 0xffffffff);
    write_long("WDOGRAM", S::WDOGNUM);
    wr_word(c, machine::kSysctrl, S::SYSCINIT | S::WPIROM);
    write_word("SYSCOPY", S::SYSCINIT | S::WPIROM);
    const auto io = sym("gspioinit_t"), end = sym("giiend");
    if (!error.empty() || end <= io || end - io > machine::kGspIoEnd - machine::kGspIoBase) {
        error = "free-play startup: invalid display register table";
        return false;
    }
    for (uint32_t off = 0; off < end - io; off += 16)
        wr_word(c, machine::kGspIoBase + off, rd_word(c, io + off));
    if (natives) {
        initialize_game_display(c);
        initialize_process_lists(c);
    } else if (!run("display_init") || !run("process_init")) return false;
    write_word("GAMSTATE", G::INAMODE);
    write_long("RAND", 0x81261a8c);
    write_long("swstack_p", sym("swstacktop"));
    if (natives) {
        // MAIN::dip_init's four startup words, from the configured options before board encoding.
        const unsigned two_players = dip_on & 1u;
        constexpr unsigned counter_modes[] = {2, 3, 1, 2};
        write_word("NPLAYERS", two_players ? 2 : 4);
        write_word("TWOPLAYERS", two_players);
        write_word("COUNTER_MODE", counter_modes[dip_on >> 14]);
        write_word("VALIDATOR", (dip_on >> 1) & 1u);
        if (!error.empty()) return false;
    } else if (!run("dip_init")) return false;
    const auto spawn = [&](uint32_t pid, const char *entry) {
        const auto start = sym(entry);
        if (!start || !error.empty()) return false;
        if (natives) {
            if (create(c, pid, start)) return true;
            error = std::string("free-play startup: could not create ") + entry;
            return false;
        }
        c->r[A1] = pid;
        c->r[A7] = start;
        return run("GETPRC");
    };
    if (!spawn(G::QSNDRST_PID, "qsndrst_proc")) return false;
    if (natives) reset_voice_queue(c);
    else if (!run("RESET_VOICE_QUEUE")) return false;
    if (!spawn(G::VOICE_PID, "ANNOUNCE_VOICE")) return false;
    write_word("DISPLAYON", 1);
    if (!natives && !run("INIT_TAB")) return false; // HSTD's startup hook is an empty return.
    if (!spawn(G::AMODE_PID, "attract_mode")) return false;
    set_program_counter(c, sym("mainlp"));
    if (m.process_frame.phase == ProcessFrame::external) m.process_frame.phase = ProcessFrame::starting;
    set_status(c, status(c) | GSP_ST_IE);
    return error.empty();
}

}  // namespace

bool start_free_play(Core &core, machine::Machine &m, bool natives, unsigned dip_on, std::string &error)
{
    return start_free_play(core, m, natives, dip_on, error,
                           [&](const char *name) { return game::symbol(m, name); });
}

}  // namespace wwf::game

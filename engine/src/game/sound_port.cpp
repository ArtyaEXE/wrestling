// DCSSOUND.ASM sends a sound call as two bytes, waiting for the board after each byte.
#include "game/sound_port.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>

namespace wwf::game {
namespace {
struct { uint32_t muted, output, status, first_channel, channels_end; } port;
native::Probe suppressed("SNDSND: sounds off"), negative("SNDSND: negative call"),
              busy("poll_sirq: board busy"), timeout("poll_sirq: timeout"),
              direct_word("SNDSND: direct command word");

bool send_direct(gsp_t *c, uint32_t command)
{
    if (c->fs[0] != 16 || c->fs[1] != 32) return false;
    auto &board = *machine::machine_of(c);
    if (!board.try_send_sound_command(rd_long(c, port.output), rd_long(c, port.status),
                                      static_cast<uint16_t>(command))) return false;
    native::hit(direct_word);
    // The final ready read sets N. Its address addition clears carry.
    c->c = 0;
    set_result_flags(c, 0xffffff80u);
    return true;
}

void wait_for_sound_board(gsp_t *c)
{
    for (uint32_t remaining = 130; remaining; --remaining) {
        const auto address = gsp_add(c, rd_long(c, port.status), eq::sys::B_SIRQ - 7, 0);
        const auto status = gsp_sext(gsp_rd(c, address, 8), 8);
        c->r[A1] = status;
        set_result_flags(c, status);
        if (static_cast<int32_t>(status) < 0) return;
        native::hit(busy);
    }
    native::hit(timeout);
}
}

bool send_sound_word(gsp_t *c, uint32_t command)
{
    auto &r = c->r;
    const uint32_t saved[] = {r[A0], r[A1], r[A2], command, r[A4]};
    constexpr uint32_t save_bits = (A4 - A0 + 1) * 32;
    r[SP] -= save_bits;
    r[A0]=rd_word(c,port.muted);
    if (r[A0]) {
        native::hit(suppressed);
        set_result_flags(c,r[A0]);
    } else if (command & 0x80000000u) {
        native::hit(negative);
        set_result_flags(c,command);
    } else if (!send_direct(c, command)) {
        r[A0]=command;
        r[A3]=gsp_srl(c,gsp_sll(c,command,16),24);
        r[A4]=gsp_ld(c,port.output,1);
        set_result_flags(c,r[A4]);
        gsp_st(c,r[A4],0,r[A3]);
        r[A2]=0;
        { Frame poll(c); wait_for_sound_board(c); }
        r[A0]=gsp_srl(c,gsp_sll(c,command,24),24);
        r[A4]=gsp_ld(c,port.output,1);
        set_result_flags(c,r[A4]);
        gsp_st(c,r[A4],0,r[A0]);
        { Frame poll(c); wait_for_sound_board(c); }
    }
    r[SP] += save_bits;
    std::copy_n(saved, A4 - A0 + 1, r + A0);
    return true;
}

bool call_sound_word(gsp_t *c, uint32_t command)
{
    const auto sp = c->r[SP];
    gsp_push(c, kGspBack);
    const bool ok = send_sound_word(c, command);
    if (ok) c->r[SP] = sp;
    return ok;
}

bool silence_demo_sound(gsp_t *c)
{
    const auto a0 = c->r[A0], a1 = c->r[A1];
    c->r[SP] -= 2 * 32;
    if (!call_sound_word(c, 0)) return false;
    for (uint32_t slot = port.first_channel; slot < port.channels_end; slot += 16)
        wr_word(c, slot, 0);
    gsp_sub(c, port.channels_end, port.channels_end, 0); // Final CMPI in clear_sound_ram.
    c->r[SP] += 2 * 32;
    c->r[A1] = a1;
    c->r[A0] = a0;
    return true;
}

void bind_sound_port(const Symbols &s)
{
    port={s("SOUNDSUP"),s("_sound_addr"),s("_soundirq_addr"),s("chan1ram"),s("chan4scp")+32};
}

bool register_sound_port(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_sound_port(s);
    const auto entry=s("SNDSND");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(entry, [](gsp_t *c) { send_sound_word(c, c->r[A3]); return returns(c); }, "SNDSND")) {
        error="cannot register sound board output";
        return false;
    }
    return true;
}
}

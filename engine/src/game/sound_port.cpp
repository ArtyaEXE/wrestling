// DCSSOUND.ASM sends a sound call as two bytes, waiting for the board after each byte.
#include "game/sound_port.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t muted, output, status, first_channel, channels_end; } port;
native::Probe suppressed("SNDSND: sounds off"), negative("SNDSND: negative call"),
              busy("poll_sirq: board busy"), timeout("poll_sirq: timeout");

void wait_for_sound_board(gsp_t *c)
{
    auto &r=c->r;
    r[A4] = 130;
    do {
        const auto address=gsp_add(c,rd_long(c,port.status),eq::sys::B_SIRQ-7,0);
        r[A1]=gsp_sext(gsp_rd(c,address,8),8);
        set_result_flags(c,r[A1]);
        if (c->n) return;
        native::hit(busy);
    } while (--r[A4]);
    native::hit(timeout);
}
}

bool send_sound_word(gsp_t *c)
{
    auto &r=c->r;
    for (int reg : {A0,A1,A2,A3,A4}) gsp_push(c,r[reg]);
    const auto command=r[A3];
    r[A0]=rd_word(c,port.muted);
    if (r[A0]) {
        native::hit(suppressed);
        set_result_flags(c,r[A0]);
    } else if (command & 0x80000000u) {
        native::hit(negative);
        set_result_flags(c,command);
    } else {
        r[A0]=command;
        r[A3]=gsp_srl(c,gsp_sll(c,command,16),24);
        r[A4]=gsp_ld(c,port.output,1);
        set_result_flags(c,r[A4]);
        gsp_st(c,r[A4],0,r[A3]);
        r[A2]=0;
        { Frame poll(c); wait_for_sound_board(c); }
        r[A0]=gsp_srl(c,gsp_sll(c,r[A0],24),24);
        r[A4]=gsp_ld(c,port.output,1);
        set_result_flags(c,r[A4]);
        gsp_st(c,r[A4],0,r[A0]);
        { Frame poll(c); wait_for_sound_board(c); }
    }
    for (int reg : {A4,A3,A2,A1,A0}) r[reg]=gsp_pop(c);
    return true;
}

bool silence_demo_sound(gsp_t *c)
{
    gsp_push(c, c->r[A0]);
    gsp_push(c, c->r[A1]);
    if (!call_cpp<send_sound_word>(c, {{A3, 0}})) return false;
    for (uint32_t slot = port.first_channel; slot < port.channels_end; slot += 16)
        wr_word(c, slot, 0);
    gsp_sub(c, port.channels_end, port.channels_end, 0); // Final CMPI in clear_sound_ram.
    c->r[A1] = gsp_pop(c);
    c->r[A0] = gsp_pop(c);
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
    if (!gsp_native_register_entry(entry,[](gsp_t *c){ send_sound_word(c); return returns(c); },"SNDSND")) {
        error="cannot register sound board output";
        return false;
    }
    return true;
}
}

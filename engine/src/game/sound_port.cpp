// DCSSOUND.ASM sends a sound call as two bytes, waiting for the board after each byte.
#include "game/sound_port.h"
#include "game/audio_state.h"
#include "game/board.h"
#include "game/sound_channels.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
uint32_t channel_address(const SoundChannel &channel, ChannelField field)
{
    switch (field) {
    case ChannelField::priority: return channel.priority;
    case ChannelField::duration: return channel.duration;
    case ChannelField::script: return channel.script;
    case ChannelField::sound: return channel.sound;
    }
    return 0;
}

bool use_channel_state(const gsp_t *c, ChannelField field, unsigned width)
{
    return c->audio_ram_base && width == (field == ChannelField::script ? 32u : 16u);
}

struct { uint32_t muted, output, status, reset, first_channel, channels_end; } port;
native::Probe suppressed("SNDSND: sounds off"), negative("SNDSND: negative call"),
              busy("poll_sirq: board busy"), timeout("poll_sirq: timeout"),
              direct_word("SNDSND: direct command word"), direct_reset("QSNDRST: direct reset"),
              direct_pulse("QSNDRST: direct boot pulse");

bool send_direct(gsp_t *c, uint32_t command)
{
    if (c->fs[0] != 16 || c->fs[1] != 32) return false;
    auto &board = *machine::machine_of(c);
    if (!try_send_sound_command(board, rd_long(c, port.output), rd_long(c, port.status),
                                static_cast<uint16_t>(command))) return false;
    native::hit(direct_word);
    // The final ready read sets N. Its address addition clears carry.
    c->c = 0;
    set_result_flags(c, 0xffffff80u);
    return true;
}
}

uint32_t SoundChannels::read(gsp_t *c, size_t index, ChannelField field, unsigned width) const
{
    if (use_channel_state(c, field, width)) return machine::machine_of(c)->gameplay_audio.channels.read(index, field);
    return read_raw(c, channel_address((*this)[index], field), width);
}

audio::Commentary *commentary_state(gsp_t *c)
{
    return c->audio_ram_base ? &machine::machine_of(c)->gameplay_audio.commentary : nullptr;
}

audio::SoundTasks *sound_task_state(gsp_t *c)
{
    return c->audio_ram_base ? &machine::machine_of(c)->gameplay_audio.tasks : nullptr;
}

void SoundChannels::write(gsp_t *c, size_t index, ChannelField field, unsigned width, uint32_t value) const
{
    if (use_channel_state(c, field, width)) machine::machine_of(c)->gameplay_audio.channels.write(index, field, value);
    else write_raw(c, channel_address((*this)[index], field), width, value);
}

void reset_sound_output(gsp_t *c)
{
    const auto control = load_field(c, port.reset, 1);
    c->r[A1] = control;
    set_result_flags(c, control);
    if (c->fs[0] == 16 && try_reset_sound(*machine::machine_of(c), control)) {
        native::hit(direct_reset);
        return;
    }
    store_field(c, control, 0, eq::sys::SNDRSTBIT | 32);
    const auto release = load_field(c, port.reset, 1);
    c->r[A1] = release;
    set_result_flags(c, release);
    store_field(c, release, 0, 32);
}

void pulse_sound_output(gsp_t *c, uint8_t byte)
{
    const auto output = load_field(c, port.output, 1);
    set_result_flags(c, output);
    if (try_send_boot_pulse(*machine::machine_of(c), output, byte)) {
        native::hit(direct_pulse);
    } else {
        write_raw(c, output, 8, byte);
    }
}

namespace {
void wait_for_sound_board(gsp_t *c)
{
    for (uint32_t remaining = 130; remaining; --remaining) {
        const auto address = gsp_add(c, rd_long(c, port.status), eq::sys::B_SIRQ - 7, 0);
        const auto status = gsp_sext(read_raw(c, address, 8), 8);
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
    set_stack_pointer(c, stack_pointer(c) - save_bits);
    r[A0] = read_audio_word(c, port.muted, &audio::Commentary::suppressed);
    if (r[A0]) {
        native::hit(suppressed);
        set_result_flags(c,r[A0]);
    } else if (command & 0x80000000u) {
        native::hit(negative);
        set_result_flags(c,command);
    } else if (!send_direct(c, command)) {
        r[A0]=command;
        r[A3]=gsp_srl(c,gsp_sll(c,command,16),24);
        r[A4]=load_field(c,port.output,1);
        set_result_flags(c,r[A4]);
        store_field(c,r[A4],0,r[A3]);
        r[A2]=0;
        { Frame poll(c); wait_for_sound_board(c); }
        r[A0]=gsp_srl(c,gsp_sll(c,command,24),24);
        r[A4]=load_field(c,port.output,1);
        set_result_flags(c,r[A4]);
        store_field(c,r[A4],0,r[A0]);
        { Frame poll(c); wait_for_sound_board(c); }
    }
    set_stack_pointer(c, stack_pointer(c) + save_bits);
    std::copy_n(saved, A4 - A0 + 1, r + A0);
    return true;
}

bool call_sound_word(gsp_t *c, uint32_t command)
{
    const auto sp = stack_pointer(c);
    push_word(c, kGspBack);
    const bool ok = send_sound_word(c, command);
    if (ok) set_stack_pointer(c, sp);
    return ok;
}

bool silence_demo_sound(gsp_t *c)
{
    const auto a0 = c->r[A0], a1 = c->r[A1];
    set_stack_pointer(c, stack_pointer(c) - 2 * 32);
    if (!call_sound_word(c, 0)) return false;
    if (c->audio_ram_base) machine::machine_of(c)->gameplay_audio.channels.clear_for_attract();
    else for (uint32_t slot = port.first_channel; slot < port.channels_end; slot += 16)
        wr_word(c, slot, 0);
    gsp_sub(c, port.channels_end, port.channels_end, 0); // Final CMPI in clear_sound_ram.
    set_stack_pointer(c, stack_pointer(c) + 2 * 32);
    c->r[A1] = a1;
    c->r[A0] = a0;
    set_result_flags(c, a0);
    return true;
}

void bind_sound_port(const Symbols &s)
{
    port={s("SOUNDSUP"),s("_sound_addr"),s("_soundirq_addr"),s("_coin_counter_addr"),s("chan1ram"),s("chan4scp")+32};
}

bool register_sound_port(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_sound_port(s);
    const auto entry=s("SNDSND");
    if (!error.empty()) return false;
    if (!register_native_entry(entry, [](gsp_t *c) { send_sound_word(c, c->r[A3]); return returns(c); }, "SNDSND")) {
        error="cannot register sound board output";
        return false;
    }
    return true;
}
}

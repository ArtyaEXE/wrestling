// DCSSOUND.ASM advances three announcer timers and the four independent tune channels each tick.
#include "game/sound_tick.h"
#include "game/sound_port.h"
#include <array>

namespace wwf::game {
namespace {
struct Channel { uint32_t priority, duration, script; };
struct {
    std::array<uint32_t, 3> announcers;
    std::array<Channel, 4> channels;
    uint32_t commands, send, set_priority, end, sleep, alternate, sound;
    uint32_t duration_offset, script_offset;
} audio;
native::Probe announcer("snd_update: an announcer counts down"), channel("snd_update: a channel counts down"),
    released("snd_update: a channel done: priority 0"), tune("snd_update: a tune script goes on"),
    sent("tune: send"), priority("tune: set priority in script"), ended("tune: end"), slept("tune: sleep"),
    first_player("tune: player one sound"), second_player("tune: player two sound"),
    indirect("tune: indirect command outside table");

bool count_down(gsp_t *c, uint32_t address, native::Probe &probe)
{
    auto &remaining = c->r[A0];
    remaining = rd_word(c, address);
    set_result_flags(c, remaining);
    if (!remaining) return false;
    native::hit(probe);
    remaining = gsp_sub(c, remaining, 1, 0);
    gsp_st(c, address, 0, remaining);
    return remaining == 0;
}

uint32_t select_player_sound(gsp_t *c, uint32_t sound)
{
    auto &r = c->r;
    save_register(c, r[A1]);
    // The nearest end marker before this command is followed three bytes later by the channel.
    do {
        r[A1] -= 8;
    } while (gsp_rd(c, r[A1], 8) != 3);
    r[A2] = gsp_sext(gsp_rd(c, r[A1] + 24, 8), 8);
    r[A1] = restore_register(c);
    if (r[A2] == 1 || r[A2] == 2) {
        native::hit(first_player);
    } else {
        native::hit(second_player);
        sound = gsp_sext(gsp_rd(c, r[A1], 8), 8) << 8;
    }
    r[A1] = gsp_add(c, r[A1], 8, 0);
    return sound;
}

bool run_tune(gsp_t *c)
{
    auto &r = c->r;
    for (;;) {
        const auto word = rd_word(c, r[A1]) & 0xffffu;
        r[A1] += c->fs[0];
        const uint32_t command = word & 0xffu;
        // The original returns the actual dispatch target in A2 and uses the active long field to read it.
        const auto slot = gsp_add(c, (command - 1) * 32, audio.commands, 0);
        r[A2] = gsp_ld(c, slot, 1);
        set_result_flags(c, r[A2]);
        if (r[A2] == audio.end) {
            native::hit(ended);
            r[A3] = word;
            gsp_st(c, r[A0], 0, 0);
            gsp_st(c, r[A0] + audio.duration_offset, 0, 0);
            gsp_st(c, r[A0] + audio.script_offset, 1, 0);
        } else if (r[A2] == audio.sleep) {
            native::hit(slept);
            r[A3] = gsp_srl(c, word, 8);
            gsp_st(c, r[A0] + audio.duration_offset, 0, r[A3]);
            gsp_st(c, r[A0] + audio.script_offset, 1, r[A1]);
        } else if (r[A2] == audio.set_priority) {
            native::hit(priority);
            r[A3] = gsp_srl(c, word, 8);
            gsp_st(c, r[A1], 0, r[A3]); // The script itself is the destination of TC_SETPRI.
            continue;
        } else if (r[A2] == audio.send || r[A2] == audio.alternate) {
            if (r[A2] == audio.send) native::hit(sent);
            const auto sound = r[A2] == audio.alternate ? select_player_sound(c, word) : word;
            if (!call_sound_word(c, gsp_srl(c, sound, 8))) return false;
            continue;
        } else {
            native::hit(indirect);
            if (r[A2] == audio.sound) return send_sound_word(c, word);
            // An out-of-table word is still a guest tail jump, with the tune caller's return on the stack.
            r[A3] = word;
            return jump(c, r[A2]);
        }
        r[A1] = 0;
        c->z = 1;
        return true;
    }
}
}

bool advance_sound_tick(gsp_t *c)
{
    for (auto duration : audio.announcers) count_down(c, duration, announcer);
    for (const auto &ch : audio.channels) {
        if (!count_down(c, ch.duration, channel)) continue;
        c->r[A1] = gsp_ld(c, ch.script, 1);
        set_result_flags(c, c->r[A1]);
        if (!c->r[A1]) {
            native::hit(released);
            gsp_st(c, ch.priority, 0, 0);
            continue;
        }
        native::hit(tune);
        c->r[A0] = ch.priority;
        if (!call_cpp<run_tune>(c)) return false;
    }
    return true;
}

void bind_sound_tick(const Symbols &s)
{
    bind_sound_port(s);
    audio.announcers = {s("vincedur"), s("randydur"), s("howarddur")};
    audio.channels = {{{s("chan1pri"), s("chan1dur"), s("chan1scp")},
                       {s("chan2pri"), s("chan2dur"), s("chan2scp")},
                       {s("chan3pri"), s("chan3dur"), s("chan3scp")},
                       {s("chan4pri"), s("chan4dur"), s("chan4scp")}}};
    audio.duration_offset = audio.channels[0].duration - audio.channels[0].priority;
    audio.script_offset = audio.channels[0].script - audio.channels[0].priority;
    audio.commands = s("tune_commands");
    audio.send = s("tc_send");
    audio.set_priority = s("tc_setpri");
    audio.end = s("tc_endtune");
    audio.sleep = s("tc_sleep");
    audio.alternate = s("tc_send2");
    audio.sound = s("SNDSND");
}

bool register_sound_tick(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_tick(s);
    const auto tick = s("snd_update"), commands = s("do_tune_commands");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(tick, [](gsp_t *c) { return advance_sound_tick(c) ? returns(c) : 1; }, "snd_update") ||
        !gsp_native_register_entry(commands, [](gsp_t *c) { return run_tune(c) ? returns(c) : 1; }, "do_tune_commands")) {
        error = "cannot register sound update and tune commands";
        return false;
    }
    return true;
}
}

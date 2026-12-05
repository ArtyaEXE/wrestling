// DCSSOUND.ASM advances three announcer timers and the four independent tune channels each tick.
#include "game/sound_tick.h"
#include "game/sound_channels.h"
#include "game/sound_port.h"
#include <array>

namespace wwf::game {
namespace {
enum TuneCommand { Send, SetPriority, End, Sleep, Alternate, TuneCommandCount };
struct {
    std::array<uint32_t, 3> announcers;
    SoundChannels channels;
    std::array<uint32_t, TuneCommandCount> handlers;
    uint32_t commands, sound;
    uint32_t duration_offset, script_offset;
} audio;
native::Probe announcer("snd_update: an announcer counts down"), channel("snd_update: a channel counts down"),
    released("snd_update: a channel done: priority 0"), tune("snd_update: a tune script goes on"),
    sent("tune: send"), priority("tune: set priority in script"), ended("tune: end"), slept("tune: sleep"),
    first_player("tune: player one sound"), second_player("tune: player two sound"),
    indirect("tune: indirect command outside table");

bool count_down(gsp_t *c, uint32_t address, native::Probe &probe)
{
    auto remaining = rd_word(c, address);
    c->r[A0] = remaining;
    set_result_flags(c, remaining);
    if (!remaining) return false;
    native::hit(probe);
    remaining = gsp_sub(c, remaining, 1, 0);
    c->r[A0] = remaining;
    gsp_st(c, address, 0, remaining);
    return remaining == 0;
}

uint32_t select_player_sound(gsp_t *c, uint32_t sound, uint32_t &cursor)
{
    auto &r = c->r;
    const auto saved = saved_register_value(c, cursor);
    // The nearest end marker before this command is followed three bytes later by the channel.
    auto marker = cursor;
    do { marker -= 8; } while (gsp_rd(c, marker, 8) != 3);
    const auto player_channel = gsp_sext(gsp_rd(c, marker + 24, 8), 8);
    r[A2] = player_channel;
    set_result_flags(c, saved);
    if (player_channel == 1 || player_channel == 2) {
        native::hit(first_player);
    } else {
        native::hit(second_player);
        sound = gsp_sext(gsp_rd(c, saved, 8), 8) << 8;
    }
    cursor = gsp_add(c, saved, 8, 0);
    r[A1] = cursor;
    return sound;
}

bool run_tune(gsp_t *c, uint32_t track_priority, uint32_t cursor)
{
    auto &r = c->r;
    for (;;) {
        const auto word = rd_word(c, cursor) & 0xffffu;
        cursor += c->fs[0];
        r[A1] = cursor;
        const auto index = (word & 0xffu) - 1;
        const auto slot = gsp_add(c, index * 32, audio.commands, 0);
        // Keep the projected address and original out-of-table behavior for legacy callers.
        const auto target = index < audio.handlers.size() && c->fs[1] == 32 ? audio.handlers[index] : gsp_ld(c, slot, 1);
        r[A2] = target;
        set_result_flags(c, target);
        if (target == audio.handlers[End]) {
            native::hit(ended);
            r[A3] = word;
            gsp_st(c, track_priority, 0, 0);
            gsp_st(c, track_priority + audio.duration_offset, 0, 0);
            gsp_st(c, track_priority + audio.script_offset, 1, 0);
        } else if (target == audio.handlers[Sleep]) {
            native::hit(slept);
            r[A3] = gsp_srl(c, word, 8);
            gsp_st(c, track_priority + audio.duration_offset, 0, r[A3]);
            gsp_st(c, track_priority + audio.script_offset, 1, cursor);
        } else if (target == audio.handlers[SetPriority]) {
            native::hit(priority);
            r[A3] = gsp_srl(c, word, 8);
            gsp_st(c, cursor, 0, r[A3]); // The script itself is the destination of TC_SETPRI.
            continue;
        } else if (target == audio.handlers[Send] || target == audio.handlers[Alternate]) {
            if (target == audio.handlers[Send]) native::hit(sent);
            const auto sound = target == audio.handlers[Alternate] ? select_player_sound(c, word, cursor) : word;
            if (!call_sound_word(c, gsp_srl(c, sound, 8))) return false;
            continue;
        } else {
            native::hit(indirect);
            if (target == audio.sound) return send_sound_word(c, word);
            // An out-of-table word is still a guest tail jump, with the tune caller's return on the stack.
            r[A3] = word;
            return jump(c, target);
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
        const auto cursor = gsp_ld(c, ch.script, 1);
        c->r[A1] = cursor;
        set_result_flags(c, cursor);
        if (!cursor) {
            native::hit(released);
            gsp_st(c, ch.priority, 0, 0);
            continue;
        }
        native::hit(tune);
        c->r[A0] = ch.priority;
        if (!call_cpp<run_tune>(c, {}, 1, ch.priority, cursor)) return false;
    }
    return true;
}

void bind_sound_tick(const Symbols &s)
{
    bind_sound_port(s);
    audio.announcers = {s("vincedur"), s("randydur"), s("howarddur")};
    audio.channels = bind_sound_channels(s);
    audio.duration_offset = audio.channels[0].duration - audio.channels[0].priority;
    audio.script_offset = audio.channels[0].script - audio.channels[0].priority;
    audio.commands = s("tune_commands");
    audio.handlers = {s("tc_send"), s("tc_setpri"), s("tc_endtune"), s("tc_sleep"), s("tc_send2")};
    audio.sound = s("SNDSND");
}

bool register_sound_tick(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_tick(s);
    const auto tick = s("snd_update"), commands = s("do_tune_commands");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(tick, [](gsp_t *c) { return advance_sound_tick(c) ? returns(c) : 1; }, "snd_update") ||
        !gsp_native_register_entry(commands, [](gsp_t *c) { return run_tune(c, c->r[A0], c->r[A1]) ? returns(c) : 1; }, "do_tune_commands")) {
        error = "cannot register sound update and tune commands";
        return false;
    }
    return true;
}
}

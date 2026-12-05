// DCSSOUND.ASM advances three announcer timers and the four independent tune channels each tick.
#include "game/sound_tick.h"
#include "game/audio_state.h"
#include "game/sound_channels.h"
#include "game/sound_port.h"
#include "machine/machine.h"
#include <array>
#include <optional>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
enum TuneCommand { Send, SetPriority, End, Sleep, Alternate, TuneCommandCount };
struct {
    std::array<uint32_t, wwf::audio::Commentary::speaker_count> announcers;
    SoundChannels channels;
    std::array<uint32_t, TuneCommandCount> handlers;
    uint32_t commands, sound;
    uint32_t duration_offset, script_offset;
} audio;
native::Probe announcer("snd_update: an announcer counts down"), channel("snd_update: a channel counts down"),
    released("snd_update: a channel done: priority 0"), tune("snd_update: a tune script goes on"),
    sent("tune: send"), priority("tune: set priority in script"), ended("tune: end"), slept("tune: sleep"),
    first_player("tune: player one sound"), second_player("tune: player two sound"),
    indirect("tune: indirect command outside table"), invalid("tune: invalid script stopped");

std::optional<uint32_t> tick_timer(gsp_t *c, uint32_t remaining, native::Probe &probe)
{
    c->r[A0] = remaining;
    set_result_flags(c, remaining);
    if (!remaining) return std::nullopt;
    native::hit(probe);
    remaining = gsp_sub(c, remaining, 1, 0);
    c->r[A0] = remaining;
    return remaining;
}

void count_down_speaker(gsp_t *c, unsigned index)
{
    constexpr auto duration = &wwf::audio::Commentary::Speaker::duration;
    const auto address = audio.announcers[index];
    if (const auto remaining = tick_timer(c, read_speaker_word(c, index, address, duration), announcer))
        write_speaker_word(c, index, address, duration, *remaining);
}

bool count_down_channel(gsp_t *c, unsigned index)
{
    const auto raw = audio.channels.read(c, index, ChannelField::duration, c->fs[0]);
    const auto remaining = tick_timer(c, c->fe[0] ? gsp_sext(raw, c->fs[0]) : raw, channel);
    if (!remaining) return false;
    audio.channels.write(c, index, ChannelField::duration, c->fs[0], *remaining);
    return *remaining == 0;
}

bool tune_field(uint32_t address, unsigned bits)
{
    const auto after = uint64_t(address) + bits;
    return (address >= machine::kRamBase && after <= machine::kRamEnd) ||
           (address >= machine::kRomBase && after <= (uint64_t{1} << 32));
}

std::optional<uint32_t> select_player_sound(gsp_t *c, uint32_t sound, uint32_t &cursor)
{
    auto &r = c->r;
    const auto saved = saved_register_value(c, cursor);
    if (!tune_field(saved, 8)) return std::nullopt;
    // The nearest end marker before this command is followed three bytes later by the channel.
    const auto first = saved >= machine::kRomBase ? machine::kRomBase : machine::kRamBase;
    auto marker = cursor;
    do {
        if (marker < first + 8) return std::nullopt;
        marker -= 8;
    } while (read_raw(c, marker, 8) != 3);
    if (!tune_field(marker, 32)) return std::nullopt;
    const auto player_channel = gsp_sext(read_raw(c, marker + 24, 8), 8);
    r[A2] = player_channel;
    set_result_flags(c, saved);
    if (player_channel == 1 || player_channel == 2) {
        native::hit(first_player);
    } else {
        native::hit(second_player);
        sound = gsp_sext(read_raw(c, saved, 8), 8) << 8;
    }
    cursor = gsp_add(c, saved, 8, 0);
    r[A1] = cursor;
    return sound;
}

bool run_tune(gsp_t *c, unsigned index, uint32_t track_priority, uint32_t cursor)
{
    auto &r = c->r;
    const auto store = [&](ChannelField field, uint32_t offset, unsigned f, uint32_t value) {
        if (index < audio.channels.size()) audio.channels.write(c, index, field, c->fs[f], value);
        else store_field(c, track_priority + offset, f, value);
    };
    const auto clear = [&] {
        store(ChannelField::priority, 0, 0, 0);
        store(ChannelField::duration, audio.duration_offset, 0, 0);
        store(ChannelField::script, audio.script_offset, 1, 0);
    };
    const auto finish = [&] {
        r[A1] = 0;
        c->z = 1;
        return true;
    };
    const auto reject = [&] {
        native::hit(invalid);
        // An invalid cursor must never turn a data script into an executable address.
        if (index >= audio.channels.size()) return false;
        clear();
        return finish();
    };
    for (;;) {
        if (!tune_field(cursor, c->fs[0])) return reject();
        const auto word = rd_word(c, cursor) & 0xffffu;
        cursor += c->fs[0];
        r[A1] = cursor;
        const auto command = (word & 0xffu) - 1;
        const auto slot = gsp_add(c, command * 32, audio.commands, 0);
        const auto destination = command < audio.handlers.size() && c->fs[1] == 32 ?
            std::optional<uint32_t>{audio.handlers[command]} : legacy_tune_target(c, slot);
        if (!destination) return reject();
        const auto target = *destination;
        r[A2] = target;
        set_result_flags(c, target);
        if (target == audio.handlers[End]) {
            native::hit(ended);
            r[A3] = word;
            clear();
        } else if (target == audio.handlers[Sleep]) {
            native::hit(slept);
            r[A3] = gsp_srl(c, word, 8);
            store(ChannelField::duration, audio.duration_offset, 0, r[A3]);
            store(ChannelField::script, audio.script_offset, 1, cursor);
        } else if (target == audio.handlers[SetPriority]) {
            native::hit(priority);
            if (!tune_field(cursor, c->fs[0])) return reject();
            r[A3] = gsp_srl(c, word, 8);
            store_field(c, cursor, 0, r[A3]); // The script itself is the destination of TC_SETPRI.
            continue;
        } else if (target == audio.handlers[Send] || target == audio.handlers[Alternate]) {
            if (target == audio.handlers[Send]) native::hit(sent);
            const auto sound = target == audio.handlers[Alternate] ?
                select_player_sound(c, word, cursor) : std::optional<uint32_t>{word};
            if (!sound) return reject();
            if (!call_sound_word(c, gsp_srl(c, *sound, 8))) return false;
            continue;
        } else {
            native::hit(indirect);
            if (target == audio.sound) return send_sound_word(c, word);
            r[A3] = word;
            return dispatch_legacy_tune(c, target);
        }
        return finish();
    }
}

int run_legacy_tune(gsp_t *c)
{
    const auto priority_address = c->r[A0];
    unsigned index = 0;
    while (index < audio.channels.size() && audio.channels[index].priority != priority_address) ++index;
    return run_tune(c, index, priority_address, c->r[A1]) ? returns(c) : 1;
}
}

bool advance_sound_tick(gsp_t *c)
{
    for (unsigned index = 0; index < audio.announcers.size(); ++index) count_down_speaker(c, index);
    for (unsigned index = 0; index < audio.channels.size(); ++index) {
        if (!count_down_channel(c, index)) continue;
        const auto raw = audio.channels.read(c, index, ChannelField::script, c->fs[1]);
        const auto cursor = c->fe[1] ? gsp_sext(raw, c->fs[1]) : raw;
        c->r[A1] = cursor;
        set_result_flags(c, cursor);
        if (!cursor) {
            native::hit(released);
            audio.channels.write(c, index, ChannelField::priority, c->fs[0], 0);
            continue;
        }
        native::hit(tune);
        const auto track = audio.channels[index].priority;
        c->r[A0] = track;
        if (!call_cpp<run_tune>(c, {}, 1, index, track, cursor)) return false;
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
    if (!register_native_entry(tick, [](gsp_t *c) { return advance_sound_tick(c) ? returns(c) : 1; }, "snd_update") ||
        !register_native_entry(commands, run_legacy_tune, "do_tune_commands")) {
        error = "cannot register sound update and tune commands";
        return false;
    }
    return true;
}
}

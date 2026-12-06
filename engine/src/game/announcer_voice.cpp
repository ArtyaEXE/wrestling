// DCSSOUND.ASM chooses the announcer for a clip and lets a new line interrupt the same speaker.
#include "game/sound_effects.h"
#include "game/announcer_voice.h"
#include "game/audio_state.h"
#include "game/sound_catalog.h"
#include "game/sound_channels.h"
#include "game/sound_port.h"
#include <algorithm>
#include <array>
#include <optional>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct Speaker { size_t index; uint32_t channel, duration; };
using SpeakerField = audio::Commentary::Speaker;
struct SpeakerState { Speaker speaker; uint32_t remaining; };
struct {
    uint32_t legacy_catalog;
    Speaker vince, randy, howard;
    SoundChannels tracks;
} voices;
native::Probe vince_line("WHO_IS_IT: Vince"), randy_line("WHO_IS_IT: Randy or Jerry"), howard_line("WHO_IS_IT: Howard"),
    outside("WHO_IS_IT: not an announcer clip"), cut("announcer_sound: cuts his own call off"),
    fresh("announcer_sound: a new call (triple_sound)"), bad_track("announcer_sound: invalid speaker channel");

void reject_clip(gsp_t *c, uint32_t row, uint32_t clip)
{
    native::hit(outside);
    const auto first_row = voices.legacy_catalog + sound_data::kVinceFirst * 32;
    const auto bound = static_cast<int32_t>(row) < static_cast<int32_t>(first_row) ? sound_data::kVinceFirst
        : clip < sound_data::kJerryFirst ? sound_data::kJerryFirst : sound_data::kCommandCount;
    gsp_sub(c, row, voices.legacy_catalog + bound * 32, 0);
    c->c = 1;
}

std::optional<SpeakerState> active_speaker(gsp_t *c, uint32_t clip)
{
    auto &r = c->r;
    r[A1] = voices.legacy_catalog + clip * 32;
    const Speaker *speaker = nullptr;
    switch (sound_data::announcer_for_clip(clip)) {
    case sound_data::Announcer::vince:
        speaker = &voices.vince;
        native::hit(vince_line);
        break;
    case sound_data::Announcer::randy:
        speaker = &voices.randy;
        native::hit(randy_line);
        break;
    case sound_data::Announcer::howard:
        speaker = &voices.howard;
        native::hit(howard_line);
        break;
    case sound_data::Announcer::none:
        reject_clip(c, r[A1], clip);
        return std::nullopt;
    }
    const auto remaining = read_speaker_word(c, speaker->index, speaker->duration, &SpeakerField::duration);
    r[A1] = speaker->channel;
    r[A2] = speaker->duration;
    r[A14] = remaining;
    set_result_flags(c, remaining);
    c->c = 0;
    return SpeakerState{*speaker, remaining};
}

bool replace_voice(gsp_t *c, uint32_t clip, Speaker speaker, uint32_t &queue_ticks)
{
    auto &r = c->r;
    const auto [settings, first_channel] = read_sound_command(c, clip);
    const auto duration = settings & 0xffu;
    const auto priority = gsp_sra(c, settings, 8);
    r[A3] = duration;
    r[A4] = priority;
    r[A5] = first_channel;
    const auto track = read_speaker_word(c, speaker.index, speaker.channel, &SpeakerField::channel);
    if (track < 1 || track > voices.tracks.size()) {
        native::hit(bad_track);
        gsp_sub(c, track - 3, 1, 0); // Last of the four channel comparisons.
        queue_ticks = ~0u;
        r[A0] = queue_ticks;
        set_result_flags(c, r[A0]);
        return true;
    }
    native::hit(cut);
    const auto command = first_channel + track - 1;
    voices.tracks.write(c, track - 1, ChannelField::priority, c->fs[0], priority);
    voices.tracks.write(c, track - 1, ChannelField::duration, c->fs[0], duration);
    write_speaker_word(c, speaker.index, speaker.duration, &SpeakerField::duration, duration);
    queue_ticks = duration;
    r[A0] = queue_ticks;
    r[A5] = command;
    c->c = 0; // The channel comparison ended on equality.
    set_result_flags(c, r[A5]);
    return call_sound_word(c, command);
}

bool play_announcer_voice(gsp_t *c, uint32_t request, uint32_t *queue_ticks)
{
    auto &r = c->r;
    const std::array<uint32_t, 5> saved{r[A1], r[A2], r[A3], r[A4], r[A5]};
    const auto clip = sound_data::command_index(request);
    const auto speaker = active_speaker(c, clip);
    uint32_t ticks = ~0u;
    if (!speaker) {
        r[A0] = ticks;
        set_result_flags(c, ticks);
    } else {
        const auto saved_bits = static_cast<uint32_t>(saved.size()) * 32;
        set_stack_pointer(c, stack_pointer(c) - saved_bits);
        if (speaker->remaining) {
            if (!replace_voice(c, clip, speaker->speaker, ticks)) return false;
        } else {
            native::hit(fresh);
            SoundEffectPlayback playback;
            if (!call_sound_effect(c, request, playback)) return false;
            const auto packed = (playback.channel << 16) | playback.duration;
            const auto &selected = speaker->speaker;
            write_speaker_word(c, selected.index, selected.duration, &SpeakerField::duration, packed);
            set_result_flags(c, packed);
            ticks = playback.duration;
            r[A0] = ticks;
            r[A14] = gsp_sra(c, packed, 16);
            write_speaker_word(c, selected.index, selected.channel, &SpeakerField::channel, playback.channel);
        }
        set_stack_pointer(c, stack_pointer(c) + saved_bits);
    }
    std::copy(saved.begin(), saved.end(), r + A1);
    if (queue_ticks) *queue_ticks = ticks;
    return true;
}
}

bool announcer_available(gsp_t *c, uint32_t request)
{
    const auto speaker = active_speaker(c, sound_data::command_index(request));
    return !speaker || speaker->remaining == 0;
}

bool call_announcer_voice(gsp_t *c, uint32_t request, uint32_t &queue_ticks)
{
    return call_cpp<play_announcer_voice>(c, {{A0, request}}, 1, request, &queue_ticks);
}

void bind_announcer_voice(const Symbols &s)
{
    bind_sound_effects(s);
    voices = {s("triple_sndtab"), {0, s("vincechan"), s("vincedur")}, {1, s("randychan"), s("randydur")},
              {2, s("howardchan"), s("howarddur")}, bind_sound_channels(s)};
}

bool register_announcer_voice(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_announcer_voice(s);
    const auto identify = s("WHO_IS_IT"), play = s("announcer_sound");
    if (!error.empty()) return false;
    if (!register_native_entry(identify, [](gsp_t *c) { announcer_available(c, c->r[A0]); return returns(c); }, "WHO_IS_IT") ||
        !register_native_entry(play, [](gsp_t *c) { return play_announcer_voice(c, c->r[A0], nullptr) ? returns(c) : 1; }, "announcer_sound")) {
        error = "cannot register announcer voice routines";
        return false;
    }
    return true;
}
}

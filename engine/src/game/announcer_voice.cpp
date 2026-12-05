// DCSSOUND.ASM chooses the announcer for a clip and lets a new line interrupt the same speaker.
#include "game/sound_effects.h"
#include "game/announcer_voice.h"
#include "game/sound_catalog.h"
#include "game/sound_port.h"
#include <algorithm>
#include <array>
#include <optional>

namespace wwf::game {
namespace {
struct Speaker { uint32_t channel, duration; };
struct SpeakerState { Speaker speaker; uint32_t remaining; };
struct Track { uint32_t priority, duration; };
struct {
    uint32_t legacy_catalog;
    Speaker vince, randy, howard;
    std::array<Track, 4> tracks;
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
    const auto remaining = rd_word(c, speaker->duration);
    r[A1] = speaker->channel;
    r[A2] = speaker->duration;
    r[A14] = remaining;
    set_result_flags(c, remaining);
    c->c = 0;
    return SpeakerState{*speaker, remaining};
}

bool replace_voice(gsp_t *c, uint32_t clip, Speaker speaker)
{
    auto &r = c->r;
    const auto [settings, first_channel] = read_sound_command(c, clip);
    const auto duration = settings & 0xffu;
    const auto priority = gsp_sra(c, settings, 8);
    r[A3] = duration;
    r[A4] = priority;
    r[A5] = first_channel;
    const auto track = rd_word(c, speaker.channel);
    if (track < 1 || track > voices.tracks.size()) {
        native::hit(bad_track);
        gsp_sub(c, track - 3, 1, 0); // Last of the four channel comparisons.
        r[A0] = ~0u;
        set_result_flags(c, r[A0]);
        return true;
    }
    native::hit(cut);
    const auto &target = voices.tracks[track - 1];
    const auto command = first_channel + track - 1;
    gsp_st(c, target.priority, 0, priority);
    gsp_st(c, target.duration, 0, duration);
    gsp_st(c, speaker.duration, 0, duration);
    r[A0] = duration;
    r[A5] = command;
    c->c = 0; // The channel comparison ended on equality.
    set_result_flags(c, r[A5]);
    return call_sound_word(c, command);
}
}

bool identify_announcer(gsp_t *c)
{
    active_speaker(c, sound_data::command_index(c->r[A0]));
    return true;
}

bool play_announcer_voice(gsp_t *c)
{
    auto &r = c->r;
    const std::array<uint32_t, 5> saved{r[A1], r[A2], r[A3], r[A4], r[A5]};
    const auto clip = sound_data::command_index(r[A0]);
    const auto speaker = active_speaker(c, clip);
    if (!speaker) {
        r[A0] = ~0u;
        set_result_flags(c, r[A0]);
    } else {
        const auto saved_bits = static_cast<uint32_t>(saved.size()) * 32;
        r[SP] -= saved_bits;
        if (speaker->remaining) {
            if (!replace_voice(c, clip, speaker->speaker)) return false;
        } else {
            native::hit(fresh);
            if (!call_cpp<play_sound_effect>(c)) return false;
            const auto result = r[A14];
            gsp_st(c, speaker->speaker.duration, 0, result);
            set_result_flags(c, result);
            r[A0] = result & 0xffu;
            r[A14] = gsp_sra(c, result, 16);
            gsp_st(c, speaker->speaker.channel, 0, r[A14]);
        }
        r[SP] += saved_bits;
    }
    std::copy(saved.begin(), saved.end(), r + A1);
    return true;
}

void bind_announcer_voice(const Symbols &s)
{
    bind_sound_effects(s);
    voices = {s("triple_sndtab"), {s("vincechan"), s("vincedur")},
              {s("randychan"), s("randydur")}, {s("howardchan"), s("howarddur")},
              {{{s("chan1pri"), s("chan1dur")}, {s("chan2pri"), s("chan2dur")},
                {s("chan3pri"), s("chan3dur")}, {s("chan4pri"), s("chan4dur")}}}};
}

bool register_announcer_voice(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_announcer_voice(s);
    const auto identify = s("WHO_IS_IT"), play = s("announcer_sound");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(identify, [](gsp_t *c) { identify_announcer(c); return returns(c); }, "WHO_IS_IT") ||
        !gsp_native_register_entry(play, [](gsp_t *c) { return play_announcer_voice(c) ? returns(c) : 1; }, "announcer_sound")) {
        error = "cannot register announcer voice routines";
        return false;
    }
    return true;
}
}

// DCSSOUND.ASM chooses the announcer for a clip and lets a new line interrupt the same speaker.
#include "game/sound_effects.h"
#include "game/announcer_voice.h"
#include "game/sound_port.h"
#include <array>

namespace wwf::game {
namespace {
struct Speaker { uint32_t channel, duration; };
struct Track { uint32_t priority, duration; };
struct {
    uint32_t table, first, vince_end, randy_end, howard_end, more_jerry, end;
    Speaker vince, randy, howard;
    std::array<Track, 4> tracks;
} voices;
native::Probe vince_line("WHO_IS_IT: Vince"), randy_line("WHO_IS_IT: Randy or Jerry"), howard_line("WHO_IS_IT: Howard"),
    outside("WHO_IS_IT: not an announcer clip"), cut("announcer_sound: cuts his own call off"),
    fresh("announcer_sound: a new call (triple_sound)"), bad_track("announcer_sound: invalid speaker channel");

bool rejected(gsp_t *c, uint32_t bound)
{
    native::hit(outside);
    gsp_sub(c, c->r[A1], bound, 0);
    c->c = 1;
    return true;
}

bool replace_voice(gsp_t *c)
{
    auto &r = c->r;
    const auto row = voices.table + r[A0] * 32;
    r[A3] = rd_word(c, row) & 0xffu;
    r[A4] = gsp_sra(c, rd_word(c, row), 8);
    r[A5] = rd_word(c, row + c->fs[0]);
    const auto track = rd_word(c, r[A1]);
    if (track < 1 || track > voices.tracks.size()) {
        native::hit(bad_track);
        gsp_sub(c, track - 3, 1, 0); // Last of the four channel comparisons.
        r[A0] = ~0u;
        set_result_flags(c, r[A0]);
        return true;
    }
    native::hit(cut);
    const auto &target = voices.tracks[track - 1];
    gsp_st(c, target.priority, 0, r[A4]);
    gsp_st(c, target.duration, 0, r[A3]);
    gsp_st(c, r[A2], 0, r[A3]);
    r[A0] = r[A3];
    r[A5] += track - 1;
    r[A3] = r[A5];
    c->c = 0; // The channel comparison ended on equality.
    set_result_flags(c, r[A3]);
    return call_cpp<send_sound_word>(c);
}
}

bool identify_announcer(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = voices.table + r[A0] * 32;
    const auto row = static_cast<int32_t>(r[A1]);
    const auto before = [&](uint32_t bound) { return row < static_cast<int32_t>(bound); };
    if (before(voices.first)) return rejected(c, voices.first);
    const Speaker *speaker;
    if (before(voices.vince_end)) {
        speaker = &voices.vince;
        native::hit(vince_line);
    } else if (before(voices.randy_end)) {
        speaker = &voices.randy;
        native::hit(randy_line);
    } else if (before(voices.howard_end)) {
        speaker = &voices.howard;
        native::hit(howard_line);
    } else {
        if (before(voices.more_jerry)) return rejected(c, voices.more_jerry);
        if (!before(voices.end)) return rejected(c, voices.end);
        speaker = &voices.randy;
        native::hit(randy_line);
    }
    r[A1] = speaker->channel;
    r[A2] = speaker->duration;
    r[A14] = rd_word(c, r[A2]);
    set_result_flags(c, r[A14]);
    c->c = 0;
    return true;
}

bool play_announcer_voice(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A1, A2, A3, A4, A5}) gsp_push(c, r[reg]);
    { Frame identify(c); identify_announcer(c); }
    if (c->c) {
        r[A0] = ~0u;
        set_result_flags(c, r[A0]);
    } else if (r[A14]) {
        if (!replace_voice(c)) return false;
    } else {
        native::hit(fresh);
        if (!call_cpp<play_sound_effect>(c)) return false;
        gsp_st(c, r[A2], 0, r[A14]);
        set_result_flags(c, r[A14]);
        r[A0] = r[A14] & 0xffu;
        r[A14] = gsp_sra(c, r[A14], 16);
        gsp_st(c, r[A1], 0, r[A14]);
    }
    for (int reg : {A5, A4, A3, A2, A1}) r[reg] = gsp_pop(c);
    return true;
}

void bind_announcer_voice(const Symbols &s)
{
    bind_sound_effects(s);
    voices = {s("triple_sndtab"), s("announcer_start"), s("vince_end"), s("randy_end"), s("howards_end"),
              s("more_jerry"), s("triple_end"), {s("vincechan"), s("vincedur")},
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

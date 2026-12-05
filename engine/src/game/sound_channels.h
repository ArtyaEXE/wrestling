#pragma once

#include "game/game.h"
#include "audio/channels.h"
#include <array>

namespace wwf::game {

struct SoundChannel {
    uint32_t priority, duration, sound, script, allocation_entry;
};

using audio::ChannelField;

struct SoundChannels {
    std::array<SoundChannel, audio::Channels::count> entries;

    size_t size() const { return entries.size(); }
    const SoundChannel &operator[](size_t index) const { return entries[index]; }
    uint32_t read(gsp_t *c, size_t index, ChannelField field, unsigned width) const;
    void write(gsp_t *c, size_t index, ChannelField field, unsigned width, uint32_t value) const;
};

inline SoundChannels bind_sound_channels(const Symbols &s)
{
    return {{SoundChannel{s("chan1pri"), s("chan1dur"), s("chan1snd"), s("chan1scp"), s("tsnd1")},
             {s("chan2pri"), s("chan2dur"), s("chan2snd"), s("chan2scp"), s("tsnd2")},
             {s("chan3pri"), s("chan3dur"), s("chan3snd"), s("chan3scp"), s("tsnd3")},
             {s("chan4pri"), s("chan4dur"), s("chan4snd"), s("chan4scp"), s("tsnd4")}}};
}

constexpr uint32_t stop_channel_command(unsigned channel) { return 993 + channel; }

} // namespace wwf::game

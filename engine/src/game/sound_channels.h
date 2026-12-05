#pragma once

#include "game/game.h"
#include <array>

namespace wwf::game {

struct SoundChannel {
    uint32_t priority, duration, sound, script, allocation_entry;
};

using SoundChannels = std::array<SoundChannel, 4>;

inline SoundChannels bind_sound_channels(const Symbols &s)
{
    return {{{s("chan1pri"), s("chan1dur"), s("chan1snd"), s("chan1scp"), s("tsnd1")},
             {s("chan2pri"), s("chan2dur"), s("chan2snd"), s("chan2scp"), s("tsnd2")},
             {s("chan3pri"), s("chan3dur"), s("chan3snd"), s("chan3scp"), s("tsnd3")},
             {s("chan4pri"), s("chan4dur"), s("chan4snd"), s("chan4scp"), s("tsnd4")}}};
}

constexpr uint32_t stop_channel_command(unsigned channel) { return 993 + channel; }

} // namespace wwf::game

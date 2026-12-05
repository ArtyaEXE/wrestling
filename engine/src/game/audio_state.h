#pragma once

#include "audio/gameplay.h"
#include "game/game.h"

namespace wwf::game {

audio::Commentary *commentary_state(gsp_t *c);
audio::SoundTasks *sound_task_state(gsp_t *c);

// Legacy callers can select narrower or overlapping fields. Standard callers
// reach the typed state while retaining the original signed word projection.
inline uint32_t read_audio_field(gsp_t *c, uint32_t address, uint16_t word)
{
    if (c->fs[0] != 16) return rd_word(c, address);
    return c->fe[0] ? gsp_sext(word, 16) : word;
}

inline uint32_t read_audio_word(gsp_t *c, uint32_t address, uint16_t audio::Commentary::*field)
{
    if (const auto *state = commentary_state(c)) return read_audio_field(c, address, state->*field);
    return rd_word(c, address);
}

inline void write_audio_word(gsp_t *c, uint32_t address, uint16_t audio::Commentary::*field, uint32_t value)
{
    if (auto *state = commentary_state(c)) state->*field = static_cast<uint16_t>(value);
    else wr_word(c, address, value);
}

inline uint32_t read_speaker_word(gsp_t *c, size_t index, uint32_t address, uint16_t audio::Commentary::Speaker::*field)
{
    if (const auto *state = commentary_state(c)) return read_audio_field(c, address, state->speakers[index].*field);
    return rd_word(c, address);
}

inline void write_speaker_word(gsp_t *c, size_t index, uint32_t address, uint16_t audio::Commentary::Speaker::*field, uint32_t value)
{
    if (auto *state = commentary_state(c); state && c->fs[0] == 16) state->speakers[index].*field = static_cast<uint16_t>(value);
    else store_field(c, address, 0, value);
}

inline uint32_t read_sound_task_word(gsp_t *c, uint32_t address, uint16_t audio::SoundTasks::*field)
{
    if (const auto *state = sound_task_state(c)) return read_audio_field(c, address, state->*field);
    return rd_word(c, address);
}

inline void write_sound_task_word(gsp_t *c, uint32_t address, uint16_t audio::SoundTasks::*field,
                                  uint32_t value, unsigned width = 16)
{
    if (auto *state = sound_task_state(c); state && width == 16) state->*field = static_cast<uint16_t>(value);
    else write_raw(c, address, width, value);
}

} // namespace wwf::game

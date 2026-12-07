#pragma once
#include "game/game.h"

namespace wwf::game {
namespace sound_data {
enum class ClipTable;
uint32_t project_clip_word(const gsp_t *c, uint16_t word);
uint32_t read_clip(gsp_t *c, ClipTable table, uint32_t base, uint32_t address);
}

struct SoundCommandFields { uint32_t priority_and_duration, first_channel; };
struct SoundEffectPlayback { uint32_t channel, duration, queue_ticks; bool accepted; };
SoundCommandFields read_sound_command(gsp_t *c, uint32_t clip);
void bind_sound_effects(const Symbols &s);
bool stop_sound_channels(gsp_t *c);
bool play_sound_effect(gsp_t *c);
// The same, with the sound's answer: the carry play_effect leaves (allocation.accepted).
bool play_sound_effect_answer(gsp_t *c, bool &accepted);
bool call_sound_effect(gsp_t *c, uint32_t clip, SoundEffectPlayback &playback);
bool play_fixed_sound(gsp_t *c, uint32_t sound, unsigned saved_slots = 0);
bool play_task_sound(gsp_t *c, uint32_t sound);
bool play_sound_from_input_task(gsp_t *c, uint32_t sound);
bool play_block_woosh(gsp_t *c);
bool play_block_impact(gsp_t *c);
bool play_flame_impact(gsp_t *c);
void bind_pin_commentary(const Symbols &s);
bool start_pin_commentary(gsp_t *c);
bool play_block_voice(gsp_t *c);
bool cancel_pin_prompt(gsp_t *c);
void bind_wrestler_screams(const Symbols &s);
bool play_wrestler_scream(gsp_t *c);
bool play_opponent_scream(gsp_t *c);
void bind_block_sounds(const Symbols &s);
bool play_flame_sound(gsp_t *c);
bool play_move_sound(gsp_t *c, uint32_t wrestler, uint32_t sound, LeapHeight *leap_height = nullptr);
// The same, with the answer the original caller tests: the move sound's carry. A zero fallback sound
// skips the playback and keeps the previous carry, so that case reports it unchanged.
bool play_move_sound_answer(gsp_t *c, uint32_t wrestler, uint32_t sound, LeapHeight *leap_height,
                            bool &accepted);
bool play_fighter_move_sound(gsp_t *c, uint32_t fighter, uint32_t sound);
bool play_table_sound(gsp_t *c);
bool call_table_sound(gsp_t *c, uint32_t sound, LeapHeight *leap_height = nullptr);
bool call_table_sound_answer(gsp_t *c, uint32_t sound, LeapHeight *leap_height, bool &accepted);
bool play_wrestler_sound(gsp_t *c);
bool register_sound_effects(const SymbolLookup &sym, std::string &error);
}

#pragma once
#include "game/game.h"

namespace wwf::game {
struct StrikeActors;
enum class MoveComment { face_hit, mid_hit, drop_kick, average, special, thrown_out, other_average, nasty, setup, miss, miss_yoko, count };
void bind_move_comments(const Symbols &s);
bool request_move_comment(gsp_t *c, MoveComment kind);
bool request_move_comment_answer(gsp_t *c, MoveComment kind, bool &answer);
bool move_comment_answer(gsp_t *c, MoveComment kind, bool &answer);
bool request_animation_comment(gsp_t *c, MoveComment kind, uint32_t owner, uint32_t track);
bool request_strike_comment(gsp_t *c, MoveComment kind, StrikeActors actors);
template<MoveComment kind> bool move_comment(gsp_t *c) { return request_move_comment(c, kind); }
bool announce_animation_move(gsp_t *c);
bool announce_animation_move_for(gsp_t *c, uint32_t owner);
void bind_reversal_voice(const Symbols &s);
bool reversal_voice_uses_guest(gsp_t *c, uint32_t wrestler);
bool announce_hold_reversal(gsp_t *c);
void bind_endless_sound(const Symbols &s);
bool stop_endless_sound(gsp_t *c);
bool stop_generated_endless_sound(gsp_t *c);
bool stop_move_sound(gsp_t *c);
enum class RopeComment { climb, jump };
void bind_rope_commentary(const Symbols &s);
bool request_rope_comment(gsp_t *c, uint32_t wrestler, RopeComment action);
bool request_rope_comment(gsp_t *c, uint32_t wrestler, RopeComment action, bool &answer);
void bind_voice_queue(const Symbols &s);
struct VoiceQueuePositions { uint32_t tail, head; };
VoiceQueuePositions voice_queue_positions(gsp_t *c, bool use_field_width = false);
void bind_round_commentary(const Symbols &s);
bool announce_match_result(gsp_t *c);
void bind_next_round_voice(const Symbols &s);
bool announce_next_round(gsp_t *c);
bool maybe_announce_tough_enough(gsp_t *c);
void clear_speech_history(gsp_t *c);
void reset_voice_queue(gsp_t *c);
bool add_voice(gsp_t *c);
bool enqueue_voice_clip(gsp_t *c, uint32_t clip);
bool add_voice_if_silent(gsp_t *c);
bool announce_rope_bounce(gsp_t *c);
bool start_getup_comment(gsp_t *c);
void bind_getup_comment(const Symbols &s);
bool register_match_sounds(const Symbols &s);
bool register_announcer_queue(const SymbolLookup &sym, std::string &error);
}

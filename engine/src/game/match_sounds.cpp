// DCSSOUND.ASM: crowd calls and wrestler sound effects during a round.
#include "game/fighter_motion.h"
#include "game/announcer_queue.h"
#include "game/audio_state.h"
#include "game/mproc.h"
#include "game/match_sound_data.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
namespace {
using sound_data::ClipTable;
using sound_data::read_clip;

constexpr ClipTable push_clips[] = {ClipTable::push_bret, ClipTable::push_doink, ClipTable::push_shawn,
                                    ClipTable::push_razor, ClipTable::push_lex};

struct {
    uint32_t wail, no, choke, endless, swear, dummy;
    uint32_t bone_clips, heard_proc, rug, slam;
    std::array<uint32_t, 5> push;
} attacks;
struct {
    uint32_t scream, round, sleep, die, wake;
    uint32_t shocking_wake, block, flame, blocked, pin_clips, pin_proc, pin_wake;
    uint32_t heard_wake, flame_clips;
} sounds;

bool wail(gsp_t *c)
{
    c->r[A1] = attacks.wail + fighter_word(c, c->r[A13], FighterWord::character) * 16;
    return call_cpp<play_sound_effect>(c, {{A0, read_clip(c, ClipTable::wail, attacks.wail, c->r[A1])}});
}

bool scream(gsp_t *c, uint32_t wrestler_process)
{
    auto &r = c->r;
    r[A3] = sounds.scream + fighter_word(c, wrestler_process, FighterWord::character) * 64;
    r[A3] += draw_zero_to(c, 3) * 16;
    r[A0] = read_clip(c, ClipTable::scream, sounds.scream, r[A3]);
    set_result_flags(c, r[A0]);
    if (r[A0] && !call_cpp<play_sound_effect>(c)) return false;
    return true;
}

bool endless_voice(gsp_t *c, uint32_t process, ClipTable table, uint32_t clips)
{
    if (!call_cpp<stop_endless_sound>(c)) return false;
    const auto wrestler = fighter_word(c, process, FighterWord::character);
    SoundEffectPlayback playback;
    if (!call_sound_effect(c, read_clip(c, table, clips, clips + wrestler * 16), playback)) return false;
    c->r[A14] = gsp_srl(c, (playback.channel << 16) | playback.duration, 16);
    write_audio_word(c, attacks.endless, &audio::Commentary::looping_channel, playback.channel);
    return true;
}

template<unsigned Index>
bool push_speech(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = attacks.push[Index];
    if (roll_chance(c, 500)) {
        r[A14] = read_sound_task_word(c, attacks.swear, &audio::SoundTasks::swear);
        set_result_flags(c, r[A14]);
        if (!r[A14]) {
            if (!create(c, eq::game::RAZOR_SWEAR_PID, attacks.dummy)) return false;
            const auto base = attacks.push[Index];
            const auto index = draw_zero_to(c, read_clip(c, push_clips[Index], base, base - 16));
            const auto clip = read_clip(c, push_clips[Index], base, base + index * 16);
            if (!call_cpp<play_sound_effect>(c, {{A0, clip}})) return false;
        }
    }
    return true;
}

} // namespace

bool announce_next_round(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = sounds.round + draw_zero_to(c, 8) * 32;
    r[A0] = read_clip(c, ClipTable::round_intro, sounds.round, r[A1]);
    r[A1] += 16;
    if (!call_cpp<add_voice>(c)) return false;
    r[A0] = read_clip(c, ClipTable::round_intro, sounds.round, r[A1]);
    set_result_flags(c, r[A0]);
    if (r[A0] && !call_cpp<add_voice>(c)) return false;
    return true;
}

namespace {
int pin_prompt(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = sounds.pin_clips + draw_zero_to(c, 3) * 16;
    auto clip = read_clip(c, ClipTable::pin_prompt, sounds.pin_clips, r[A1]);
    if (r[A9] == clip) clip = read_clip(c, ClipTable::pin_prompt, sounds.pin_clips, r[A1] + 16);
    r[A9] = clip;
    SoundEffectPlayback playback;
    if (!call_sound_effect(c, clip, playback)) return 1;
    const auto delay = gsp_sub(c, playback.duration, 20, 0);
    return sleep(c, sounds.sleep, delay, sounds.pin_wake);
}

template<bool (*Play)(gsp_t *)>
int sound_entry(gsp_t *c) { return Play(c) ? returns(c) : 1; }

template<bool Flame>
bool hit_effect(gsp_t *c)
{
    const auto n = draw_zero_to(c, Flame ? 4 : 2);
    const auto base = Flame ? sounds.flame : sounds.block;
    c->r[A0] = read_clip(c, Flame ? ClipTable::flame_hit : ClipTable::block, base, base + n * 16);
    return call_cpp<play_sound_effect>(c);
}

bool bone_break(gsp_t *c)
{
    const auto clip = read_clip(c, ClipTable::bone_break, attacks.bone_clips, attacks.bone_clips + 16 * draw_zero_to(c, 2));
    SoundEffectPlayback playback;
    if (!call_sound_effect(c, clip, playback)) return false;
    if (playback.accepted && !create(c, 0, attacks.heard_proc)) return false;
    return true;
}

template<bool Doink>
bool repeated_hit_voice(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, r[A13] + eq::plyr::RPT_COUNT);
    if (Doink && r[A14] <= 1) {
        r[A14] = 0;
        return call_cpp<play_sound_effect>(c, {{A0, 0x218}});
    }
    r[A14] = gsp_sub(c, r[A14], 1, 0);
    gsp_sub(c, r[A14], 4, 0);
    if (c->n == c->v) return true;
    const auto base = Doink ? attacks.slam : attacks.rug;
    const auto index = r[A14];
    r[A14] = base + index * 16;
    if (Doink && index == std::size(sound_data::clip_words::doink_slam) && c->fs[0] <= 16)
        return call_cpp<play_sound_effect>(c, {{A0, sound_data::project_clip_word(c, sound_data::kFourthDoinkSlamWord)}});
    const auto clip = read_clip(c, Doink ? ClipTable::doink_slam : ClipTable::razor_rug, base, r[A14]);
    return call_cpp<play_sound_effect>(c, {{A0, clip}});
}

template<bool Risk>
bool chance_comment(gsp_t *c)
{
    const auto value = draw_zero_to(c, 4);
    set_result_flags(c, value);
    if (!value) {
        c->r[A0] = Risk ? eq::sound::HIGH_RISK_MANUEVER : eq::sound::ARE_YOU_TOUGH_ENOUGH;
        if (!(Risk ? call_cpp<add_voice_if_silent>(c) : call_cpp<add_voice>(c))) return false;
    }
    return true;
}
} // namespace

void bind_pin_commentary(const Symbols &s)
{
    sounds.pin_proc = s("PIN_HIM_PROC");
    bind_process_lists(s);
}

bool start_pin_commentary(gsp_t *c)
{
    c->r[A9] = 0;
    return create(c, eq::game::PIN_HIM_PID, sounds.pin_proc);
}

bool cancel_pin_prompt(gsp_t *c)
{
    return call_cpp<remove_masked_processes>(c, {{A0, eq::game::PIN_HIM_PID}, {A1, ~0u}});
}

void bind_next_round_voice(const Symbols &s)
{
    sounds.round = s("RAND_START_2_3");
    bind_voice_queue(s);
}

void bind_wrestler_screams(const Symbols &s)
{
    sounds.scream = s("WHICH_SCREAM");
    bind_random(s);
    bind_sound_effects(s);
}

bool play_wrestler_scream(gsp_t *c) { return scream(c, c->r[A13]); }

bool play_opponent_scream(gsp_t *c)
{
    c->r[A4] = rd_long(c, c->r[A13] + eq::plyr::WHOIHIT);
    return scream(c, c->r[A4]);
}

void bind_block_sounds(const Symbols &s)
{
    sounds.block = s("BLOCK_SOUNDS");
    sounds.flame = s("FLAME_HIT_SOUNDS");
    sounds.blocked = s("WHICH_BLOCK_SPEECH");
    bind_sound_effects(s);
}

bool play_block_impact(gsp_t *c) { return hit_effect<false>(c); }
bool play_flame_impact(gsp_t *c) { return hit_effect<true>(c); }

bool play_block_voice(gsp_t *c)
{
    if (!roll_chance(c, 50)) return true;
    c->r[A1] = sounds.blocked + fighter_word(c, c->r[A13], FighterWord::character) * 16;
    c->r[A0] = read_clip(c, ClipTable::blocked, sounds.blocked, c->r[A1]);
    set_result_flags(c, c->r[A0]);
    return !c->r[A0] || call_cpp<play_sound_effect>(c);
}

bool play_flame_sound(gsp_t *c)
{
    const auto clip = read_clip(c, ClipTable::flame, sounds.flame_clips, sounds.flame_clips + 16 * draw_zero_to(c, 1));
    return call_cpp<play_sound_effect>(c, {{A0, clip}});
}

namespace {
struct SoundAction {
    const char *name;
    MatchSoundAction play;
    uint32_t address{};
};
SoundAction actions[] = {
    {"DO_WAIL", wail},
    {"GOUGE_SOUND", [](gsp_t *c) { return call_cpp<play_sound_effect>(c, {{A0, 0xa9}}); }},
    {"CALL_BONE_BREAK", bone_break}, {"DO_RAZOR_RUG_SPEECH", repeated_hit_voice<false>},
    {"DO_DOINK_SLAM", repeated_hit_voice<true>},
    {"DO_CHOKE", [](gsp_t *c) { return endless_voice(c, c->r[A13], ClipTable::choke, attacks.choke); }},
    {"DO_OTHERNONO", [](gsp_t *c) { return endless_voice(c, c->r[A13], ClipTable::refusal, attacks.no); }},
    {"DO_NONO", [](gsp_t *c) { return endless_voice(c, grapple_partner(c, c->r[A13]), ClipTable::refusal, attacks.no); }},
    {"DO_BRET_PUSH", push_speech<0>}, {"DO_DOINK_PUSH", push_speech<1>}, {"DO_SHAWN_PUSH", push_speech<2>},
    {"DO_RAZOR_PUSH", push_speech<3>}, {"DO_LEX_PUSH", push_speech<4>},
};
}

MatchSoundAction match_sound_action(uint32_t target)
{
    for (const auto &action : actions)
        if (action.address && action.address == target) return action.play;
    return nullptr;
}

void bind_match_sound_actions(const Symbols &s)
{
    attacks.bone_clips = s("BONE_BREAK_SOUNDS");
    attacks.heard_proc = s("DID_YOU_HEAR_THAT_PROC");
    attacks.slam = s("DOINK_WHICH_SLAM");
    attacks.rug = s("RAZOR_RUG_TABLE");
    bind_random(s);
    attacks.wail = s("WHICH_WAIL");
    attacks.no = s("WHICH_NONO");
    attacks.choke = s("WHICH_CHOKE");
    attacks.endless = s("ENDLESS_SOUND");
    attacks.swear = s("razor_swear_exists");
    attacks.dummy = s("DUMMY_WAIT");
    attacks.push = {s("BRET_WHICH"), s("DOINK_WHICH"), s("SHAWN_WHICH"), s("RAZOR_WHICH"), s("LEX_WHICH")};
    for (auto &action : actions) action.address = s(action.name);
    bind_sound_effects(s);
    bind_endless_sound(s);
    bind_process_lists(s);
}

bool maybe_announce_tough_enough(gsp_t *c) { return chance_comment<false>(c); }

bool register_match_sounds(const Symbols &s)
{
    sounds = {s("WHICH_SCREAM"), s("RAND_START_2_3"), s("PRCSLP"), s("SUCIDE"), s("DCSSOUND::DUMMY_WAIT.wake"),
              s("DCSSOUND::MAYBE_SHOCKING.wake"), s("BLOCK_SOUNDS"), s("FLAME_HIT_SOUNDS"), s("WHICH_BLOCK_SPEECH"),
              s("WHICH_PIN_HIM"), s("PIN_HIM_PROC"), s("DCSSOUND::NO_NEED_TO_DO_NEXT_ONE.wake"),
              s("DCSSOUND::DID_YOU_HEAR_THAT_PROC.wake"), s("FLAME_SOUNDS")};
    bind_match_sound_actions(s);
    if (!s.error.empty()) return false;
    for (const auto &action : actions) {
        if (!gsp_native_register_entry(action.address, [](gsp_t *c) {
                const auto play = match_sound_action(c->pc);
                return play && play(c) ? returns(c) : 1;
            }, action.name)) {
            s.error = action.name;
            return false;
        }
    }
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"DO_BLOCK_SND", sound_entry<play_block_impact>}, {"DO_FLAME_HIT_SND", sound_entry<play_flame_impact>},
        {"DO_BLOCKED", sound_entry<play_block_voice>},
        {"END_MATCH_SPEECH", sound_entry<start_pin_commentary>},
        {"PIN_HIM_PROC", [](gsp_t *c) {
            if (!roll_chance(c, 150)) return die(c, sounds.die);
            c->r[A11] = 8;
            return pin_prompt(c);
        }},
        {"DCSSOUND::NO_NEED_TO_DO_NEXT_ONE.wake", [](gsp_t *c) {
            return --c->r[A11] ? pin_prompt(c) : die(c, sounds.die);
        }},
        {"DO_SCREAM", [](gsp_t *c) { return play_wrestler_scream(c) ? returns(c) : 1; }},
        {"MAKE_HIM_SCREAM", [](gsp_t *c) { return play_opponent_scream(c) ? returns(c) : 1; }},
        {"DID_YOU_HEAR_THAT_PROC", [](gsp_t *c) { return sleep(c, sounds.sleep, 50, sounds.heard_wake); }},
        {"DCSSOUND::DID_YOU_HEAR_THAT_PROC.wake", [](gsp_t *c) {
            return call_cpp<add_voice_if_silent>(c, {{A0, eq::sound::DID_YOU_HEAR_THAT}}) ? die(c, sounds.die) : 1;
        }},
        {"MAYBE_SHOCKING", [](gsp_t *c) {
            if (!call_cpp<play_sound_effect>(c, {{A0, 0x3e}})) return 1;
            return sleep(c, sounds.sleep, 92, sounds.shocking_wake);
        }},
        {"DCSSOUND::MAYBE_SHOCKING.wake", [](gsp_t *c) {
            const auto n = draw_zero_to(c, 4);
            set_result_flags(c, n);
            if (!n && !call_cpp<add_voice_if_silent>(c, {{A0, eq::sound::SHOCKING}})) return 1;
            return die(c, sounds.die);
        }},
        {"VINCE_START_ROUND2_3", [](gsp_t *c) { return announce_next_round(c) ? returns(c) : 1; }},
        {"MAYBE_HIGH_RISK", [](gsp_t *c) { return chance_comment<true>(c) ? die(c, sounds.die) : 1; }},
        {"MAYBE_TOUGH_ENOUGH", [](gsp_t *c) { return maybe_announce_tough_enough(c) ? returns(c) : 1; }},
        {"DUMMY_WAIT", [](gsp_t *c) {
            write_sound_task_word(c, attacks.swear, &audio::SoundTasks::swear, c->r[A14] = 1);
            return sleep(c, sounds.sleep, 60, sounds.wake);
        }},
        {"DCSSOUND::DUMMY_WAIT.wake", [](gsp_t *c) {
            write_sound_task_word(c, attacks.swear, &audio::SoundTasks::swear, c->r[A14] = 0);
            c->z = 1;
            return die(c, sounds.die);
        }},
        {"KILL_PIN_HIM", [](gsp_t *c) {
            return cancel_pin_prompt(c) ? returns(c) : 1;
        }},
        {"KILL_ALL_CHANNELS", [](gsp_t *c) { return stop_sound_channels(c) ? returns(c) : 1; }}
    };
    for (auto [name, fn] : entries) {
        if (!gsp_native_register_entry(s(name), fn, name)) {
            s.error = std::string("cannot register ") + name;
            return false;
        }
    }
    return s.error.empty();
}
}

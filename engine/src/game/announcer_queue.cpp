// DCSSOUND.ASM: the announcer queue and crowd response processes.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/crowd_tracks.h"
#include "game/sound_effects.h"
#include "game/sound_catalog.h"
#include "game/sound_channels.h"
#include "game/sound_port.h"
#include "game/announcer_voice.h"
#include "game/announcer_queue.h"
#include "game/audio_state.h"
#include "game/mproc.h"
#include "game/match_sound_data.h"
#include "game/lifebar.h"
#include "game/wrestler_hit.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
using sound_data::ClipTable;
using sound_data::SpeechLayout;
using sound_data::read_clip;

std::array<uint32_t, std::size(sound_data::kClipTables)> clip_addresses;

uint32_t clip_address(ClipTable table)
{
    return table == ClipTable::none ? 0 : clip_addresses[static_cast<size_t>(table)];
}

const SpeechLayout *find_speech(uint32_t address)
{
    for (const auto &layout : sound_data::kSpeechLayouts)
        if (clip_address(layout.phrases) == address) return &layout;
    return nullptr;
}

std::optional<uint16_t> nearby_speech_word(uint32_t address)
{
    for (const auto &layout : sound_data::kSpeechLayouts) {
        const auto base = clip_address(layout.phrases);
        if (const auto word = sound_data::clip_word(layout.phrases, base, address)) return word;
        const auto distance = base - address;
        if (distance == 16) return layout.row_bits;
        if (distance == 32) return layout.last_row;
        if (layout.phrases == ClipTable::special_last_stuff) continue;
        if (distance == 48) return static_cast<uint16_t>(clip_address(layout.crowd) >> 16);
        if (distance == 64) return static_cast<uint16_t>(clip_address(layout.crowd));
        if (distance == 80) return layout.reset;
    }
    return std::nullopt;
}

uint32_t read_speech_word(gsp_t *c, ClipTable table, uint32_t base, uint32_t address)
{
    if (table != ClipTable::none && c->fs[0] <= 16) {
        if (const auto word = sound_data::clip_word(table, base, address)) return sound_data::project_clip_word(c, *word);
        // The retry loop may advance beyond a finishing phrase into the next group's header.
        if (const auto word = nearby_speech_word(address)) return sound_data::project_clip_word(c, *word);
    }
    return rd_word(c, address);
}

ClipTable find_crowd_clip(uint32_t address)
{
    constexpr ClipTable groups[] = {
        ClipTable::setup_table, ClipTable::crescendo_table, ClipTable::ropes_cheer, ClipTable::crowd_fail,
        ClipTable::crowd_special, ClipTable::crowd_cheer, ClipTable::crowd_thrown, ClipTable::crowd_ordinary
    };
    for (auto group : groups)
        if (clip_address(group) == address) return group;
    return ClipTable::none;
}

struct {
    uint32_t process, read, write, first, end;
    uint32_t sleep, loop, voice_wake, effect_wake;
} queue;
struct { uint32_t number, legacy_table; SoundChannels channels; } endless;
struct { uint32_t p1, p2, players, roster; } lineup;
uint32_t climb_clips, jump_clips;
// The queue accepts the end index. The player handles it as the end of the catalog.
constexpr auto kLastQueuedClip = sound_data::kCommandCount;
uint32_t last_voice, last_voice_cursor, reversal_table, reversal_entry;
using SpeechState = audio::Commentary;

uint32_t read_queue_position(gsp_t *c, uint32_t address, SpeechState::Position SpeechState::*position, unsigned width)
{
    if (const auto *state = commentary_state(c); state && width == 32) return queue.first + (state->*position).bits;
    const auto value = read_raw(c, address, width);
    return c->fe[1] ? gsp_sext(value, width) : value;
}

void write_queue_position(gsp_t *c, uint32_t address, SpeechState::Position SpeechState::*position, unsigned width, uint32_t value)
{
    if (auto *state = commentary_state(c); state && width == 32) (state->*position).bits = value - queue.first;
    else write_raw(c, address, width, value);
}

uint32_t read_queued_clip(gsp_t *c, uint32_t address)
{
    const SpeechState::Position slot{address - queue.first};
    if (const auto *state = commentary_state(c); state && slot.in(state->clips.size()))
        return read_audio_field(c, address, state->clips[slot.index()]);
    return rd_word(c, address);
}

void write_queued_clip(gsp_t *c, uint32_t address, unsigned width, uint32_t clip)
{
    const SpeechState::Position slot{address - queue.first};
    if (auto *state = commentary_state(c); state && width == 16 && slot.in(state->clips.size()))
        state->clips[slot.index()] = static_cast<uint16_t>(clip);
    else write_raw(c, address, width, clip);
}

struct Commentary {
    const char *event, *process, *table;
    int speaker;
    unsigned delay, chance;
    uint32_t start{}, wake{}, clips{}, entry{};
};
Commentary events[] = {
    {"CALL_FACE_HIT", "PROC_FACE_HIT", "FACE_HIT", A10, 8, 200},
    {"CALL_MID_HIT", "PROC_MID_HIT", "MID_HIT", A10, 8, 200},
    {"CALL_DROP_KICK", "PROC_DROP_KICK", "DROP_KICK", A10, 15, 400},
    {"CALL_AVERAGE_MOVE", "PROC_AVERAGE_MOVE", "AVERAGE_MOVE", A10, 10, 500},
    {"CALL_SPECIAL_MOVE", "PROC_SPECIAL_MOVE", "SPECIAL_MOVE", A13, 10, 550},
    {"CALL_THROWN_OUT", "PROC_THROWN_OUT", "THROWN_OUT", A13, 10, 500},
    {"CALL_OTHER_AVERAGE", "PROC_OTHER_AVERAGE", "OTHER_AVERAGE", A13, 10, 500},
    {"CALL_NASTY_MOVE", "PROC_NASTY_MOVE", "NASTY_MOVE", A13, 10, 500},
    {"CALL_SETUP", "PROC_SETUP_MOVE", "SETUP_MOVE", A13, 5, 500},
    {"CALL_MISSES", "PROC_MISSES", "MISSES", -1, 5, 350},
    {"CALL_MISS_YOKO", "PROC_MISS_YOKO", "MISS_YOKO", -1, 10, 400}
};
native::Probe voice_busy("IF_SILENT_ADD_VOICE: waiting or speaking"), invalid_clip("ADD_VOICE: out of range"),
              final_slot("ADD_VOICE: wrap write pointer"), rope_clip("MAYBE_BOUNCE_ROPE: request voice");
struct { uint32_t flag, dummy, wake, die; } crowd;
native::Probe crowd_start("DO_CROWD_ANYWAY: play crowd clip"), crowd_busy("DO_CROWD_ANYWAY: crowd clip still playing"),
              crowd_marker("CROWD_DUMMY: timed marker"), marker_done("CROWD_DUMMY: marker expired");
native::Probe idle("ANNOUNCE_VOICE: nothing queued"), skip("ANNOUNCE_VOICE: negative queue entry"),
              wrapped("ANNOUNCE_VOICE: queue wrapped"), voice("ANNOUNCE_VOICE: an announcer call"),
              effect("ANNOUNCE_VOICE: a sound effect"), stopped("FIND_AND_KILL_ENDLESS: killed"),
              quiet("FIND_AND_KILL_ENDLESS: none");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

} // namespace

void bind_endless_sound(const Symbols &s)
{
    bind_sound_port(s);
    endless = {s("ENDLESS_SOUND"), s("WHICH_CHANNEL"), bind_sound_channels(s)};
}

namespace {
struct EndlessStop { uint32_t priority, duration, command; };

EndlessStop endless_stop(gsp_t *c, uint32_t channel, uint32_t row)
{
    if (channel <= endless.channels.size()) {
        const auto &track = endless.channels[channel - 1];
        const auto code = stop_channel_command(channel);
        const auto command = c->fe[0] ? gsp_sext(code, c->fs[0]) : gsp_zext(code, c->fs[0]);
        return {track.priority, track.duration, command};
    }
    return {rd_long(c, row), rd_long(c, row + 32), rd_word(c, row + 64)};
}

void clear_endless_track(gsp_t *c, uint32_t channel, const EndlessStop &target)
{
    if (c->audio_ram_base && channel <= endless.channels.size()) {
        // The original long writes clear priority, duration, and the low half of the tune cursor.
        const auto index = channel - 1;
        const auto script = endless.channels.read(c, index, ChannelField::script, 32);
        endless.channels.write(c, index, ChannelField::priority, 16, 0);
        endless.channels.write(c, index, ChannelField::duration, 16, 0);
        endless.channels.write(c, index, ChannelField::script, 32, script & 0xffff0000u);
    } else {
        wr_long(c, target.priority, 0);
        wr_long(c, target.duration, 0);
    }
}

bool clear_endless_channel(gsp_t *c, bool direct)
{
    const auto channel = observed(c, read_audio_word(c, endless.number, &SpeechState::looping_channel));
    c->r[A0] = channel;
    if (channel) {
        native::hit(stopped);
        const auto row = gsp_add(c, endless.legacy_table, (channel - 1) * 128, 0);
        const auto target = endless_stop(c, channel, row);
        c->r[A1] = 0;
        c->r[A0] = target.duration;
        clear_endless_track(c, channel, target);
        c->r[A14] = row + 64;
        const auto command = observed(c, target.command);
        if (!(direct ? send_sound_word(c, command) : call_sound_word(c, command))) return false;
        c->r[A3] = 0;
        c->z = 1;
        write_audio_word(c, endless.number, &SpeechState::looping_channel, 0);
    } else {
        native::hit(quiet);
    }
    return true;
}
}

bool stop_endless_sound(gsp_t *c)
{
    auto &r = c->r;
    const auto a0 = r[A0], a1 = r[A1], a3 = r[A3], a14 = r[A14];
    set_stack_pointer(c, stack_pointer(c) - 4 * 32);
    if (!clear_endless_channel(c, false)) return false;
    set_stack_pointer(c, stack_pointer(c) + 4 * 32);
    r[A0] = a0;
    r[A1] = a1;
    r[A3] = a3;
    r[A14] = a14;
    return true;
}

bool stop_generated_endless_sound(gsp_t *c)
{
    if (c->running_slice != GSP_DIRECT_TASK || c->trace || c->block_profile) return call_cpp<stop_endless_sound>(c);

    auto &r = c->r;
    const auto a0 = r[A0], a1 = r[A1], a3 = r[A3], a14 = r[A14];
    if (!clear_endless_channel(c, true)) return false;
    r[A0] = a0;
    r[A1] = a1;
    r[A3] = a3;
    r[A14] = a14;
    return true;
}

bool stop_move_sound(gsp_t *c)
{
    if (c->running_slice != GSP_DIRECT_TASK) return call_cpp<stop_endless_sound>(c);

    const auto active_channel = read_audio_word(c, endless.number, &SpeechState::looping_channel);
    if (!active_channel) {
        native::hit(quiet);
        return true;
    }
    native::hit(stopped);
    const auto target = endless_stop(c, active_channel, endless.legacy_table + (active_channel - 1) * 128);
    clear_endless_track(c, active_channel, target);
    const auto saved_a3 = c->r[A3];
    if (!send_sound_word(c, target.command)) return false;
    c->r[A3] = saved_a3;
    write_audio_word(c, endless.number, &SpeechState::looping_channel, 0);
    return true;
}

namespace {
bool play_crowd_response(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A0,A1,A3,A5}) push_word(c,c->r[reg]);
    const auto base = r[A3];
    const auto table = find_crowd_clip(base);
    draw_zero_to(c, read_clip(c, table, base, base - 16));
    const auto row = gsp_add(c, r[A0] * 64, base, 0);
    r[A4] = row;
    r[A0] = observed(c, read_sound_task_word(c, crowd.flag, &audio::SoundTasks::crowd));
    if (!r[A0]) {
        native::hit(crowd_start);
        r[A0] = r[A4];
        if (!call_sound_word(c, observed(c, read_clip(c, table, base, row)))) return false;
        r[A9] = read_clip(c, table, base, row + 16);
        observed(c, crowd.dummy);
        if (!create(c, eq::game::CROWD_SOUND_PID, crowd.dummy)) return false;
    } else native::hit(crowd_busy);
    r[A0] = row;
    r[A3] = observed(c, read_clip(c, table, base, row + 32));
    const bool random_cheer = (r[A3] & eq::game::C_RANDOM) == 0;
    c->z = random_cheer;
    if (!random_cheer) r[A4] = observed(c, read_clip(c, table, base, row + 48));
    if (!call_cpp<crowd_cheer>(c)) return false;
    for (int reg : {A5,A3,A1,A0}) c->r[reg]=pop_word(c);
    return true;
}

int mark_crowd_clip(gsp_t *c)
{
    native::hit(crowd_marker);
    write_sound_task_word(c, crowd.flag, &audio::SoundTasks::crowd, 1, c->fs[0]);
    observed(c, c->r[A9]);
    return sleep(c, queue.sleep, c->r[A9], crowd.wake);
}

int end_crowd_clip(gsp_t *c)
{
    native::hit(marker_done);
    c->r[A0] = 0;
    c->z = 1;
    write_sound_task_word(c, crowd.flag, &audio::SoundTasks::crowd, 0, c->fs[0]);
    return die(c, crowd.die);
}

int poll_next_tick(gsp_t *c)
{
    observed(c, queue.process);
    return sleep(c, LoopSleep{queue.loop}, 1, queue.process);
}

int announce(gsp_t *c)
{
    const auto [tail, head] = voice_queue_positions(c, true);
    c->r[A1] = tail;
    c->r[A2] = head;
    if (!gsp_sub(c, head, tail, 0)) {
        native::hit(idle);
        return poll_next_tick(c);
    }
    const auto clip = read_queued_clip(c, head);
    auto next = head + c->fs[0];
    c->r[A0] = clip;
    if (!gsp_sub(c, next, queue.end, 0)) {
        native::hit(wrapped);
        next = queue.first;
    }
    c->r[A2] = next;
    write_queue_position(c, queue.read, &SpeechState::head, c->fs[1], next);
    if (static_cast<int32_t>(clip) < 0) {
        native::hit(skip);
        return poll_next_tick(c);
    }
    gsp_sub(c, clip, sound_data::kVinceFirst, 0);
    const bool spoken = clip >= sound_data::kVinceFirst;
    native::hit(spoken ? voice : effect);
    if (!call_cpp<stop_endless_sound>(c)) return 1;
    uint32_t ticks;
    if (spoken) {
        if (!call_announcer_voice(c, clip, ticks)) return 1;
    } else {
        SoundEffectPlayback playback;
        if (!call_sound_effect(c, clip, playback)) return 1;
        ticks = playback.queue_ticks;
    }
    return sleep(c, queue.sleep, ticks, spoken ? queue.voice_wake : queue.effect_wake);
}
static_assert(std::size(events) == static_cast<unsigned>(MoveComment::count));

bool create_comment(gsp_t *c, const Commentary &event, uint32_t owner, uint32_t other)
{
    if (event.speaker >= 0) {
        const auto speaker = event.speaker == A10 ? other : owner;
        c->r[A9] = rd_word(c, speaker + eq::plyr::WRESTLERNUM);
    }
    return create(c, eq::game::SOUND_PID, event.start);
}

} // namespace

void bind_move_comments(const Symbols &s)
{
    bind_process_lists(s);
    for (auto &event : events) {
        event.entry = s(event.event);
        event.start = s(event.process);
        event.wake = s((std::string("DCSSOUND::") + event.process + ".wake").c_str());
        event.clips = s(event.table);
    }
}

bool request_move_comment_answer(gsp_t *c, MoveComment kind, bool &answer)
{
    const bool ok = request_move_comment(c, kind);
    answer = c->c != 0;  // boundary: the speech queue's carry
    return ok;
}

bool move_comment_answer(gsp_t *c, MoveComment kind, bool &answer)
{
    return request_move_comment_answer(c, kind, answer);
}

bool request_move_comment(gsp_t *c, MoveComment kind)
{
    return create_comment(c, events[static_cast<unsigned>(kind)], c->r[A13], c->r[A10]);
}

bool request_animation_comment(gsp_t *c, MoveComment kind, uint32_t owner, uint32_t track)
{
    return create_comment(c, events[static_cast<unsigned>(kind)], owner, track);
}

bool request_strike_comment(gsp_t *c, MoveComment kind, StrikeActors actors)
{
    const auto &event = events[static_cast<unsigned>(kind)];
    const auto speaker = event.speaker == A10 ? actors.attacker : actors.victim;
    const auto current = current_process_locals(c);
    const auto wrestler = event.speaker >= 0 ? fighter_word(c, speaker, FighterWord::character) : current.a9;
    const ProcessLocals args{current.a8, wrestler, actors.attacker, current.a11};
    if (c->running_slice == GSP_DIRECT_TASK && spawn_process(c, actors.victim, eq::game::SOUND_PID, event.start, args)) {
        c->r[A9] = wrestler;
        return true;
    }
    const ActorFrame parent(c, actors.victim, 0);
    c->r[A9] = wrestler;
    return create(c, eq::game::SOUND_PID, event.start, actors.attacker);
}

bool announce_animation_move(gsp_t *c)
{
    return announce_animation_move_for(c, c->r[A13]);
}

bool announce_animation_move_for(gsp_t *c, uint32_t owner)
{
    c->r[A9] = fighter_word(c, owner, FighterWord::character);
    return create(c, eq::game::SOUND_PID, events[static_cast<unsigned>(MoveComment::average)].start);
}

void bind_voice_queue(const Symbols &s)
{
    last_voice = s("LAST_VOICE");
    last_voice_cursor = s("WHICH_LAST_VOICE");
    queue.first = s("ANNOUNCE_QUEUE");
    queue.end = s("EOF_ANNOUNCE_QUEUE");
    queue.read = s("CURRENT_ANN_QUEUE");
    queue.write = s("NEXT_ANN_QUEUE");
    bind_announcer_voice(s);
    bind_random(s);
}

VoiceQueuePositions voice_queue_positions(gsp_t *c, bool use_field_width)
{
    const auto width = use_field_width ? c->fs[1] : 32;
    return {read_queue_position(c, queue.write, &SpeechState::tail, width),
            read_queue_position(c, queue.read, &SpeechState::head, width)};
}

void clear_speech_history(gsp_t *c)
{
    c->r[A1] = observed(c, last_voice);
    c->r[A0] = 0;
    c->z = 1;
    if (auto *state = commentary_state(c); state && c->fs[1] == 32) {
        state->last_phrase = {};
        state->history.fill(0);
        c->r[A1] += static_cast<uint32_t>(state->history.size() * 16);
        return;
    }
    store_field(c, last_voice_cursor, 1, last_voice);
    for (unsigned i = 0; i < 2; ++i) {
        store_field(c, c->r[A1], 1, 0);
        c->r[A1] += c->fs[1];
    }
}

void reset_voice_queue(gsp_t *c)
{
    c->r[A1] = observed(c, queue.first);
    write_queue_position(c, queue.write, &SpeechState::tail, c->fs[1], queue.first);
    write_queue_position(c, queue.read, &SpeechState::head, c->fs[1], queue.first);
}

bool add_voice(gsp_t *c)
{
    auto &r = c->r;
    set_stack_pointer(c, stack_pointer(c) - c->fs[1]);
    store_field(c, stack_pointer(c), 1, r[A1]);
    r[A1] = read_queue_position(c, queue.write, &SpeechState::tail, c->fs[1]);
    gsp_sub(c, r[A0], kLastQueuedClip, 0);
    const bool valid = static_cast<int32_t>(r[A0]) >= 0 && r[A0] <= kLastQueuedClip;
    if (valid) {
        write_queued_clip(c, r[A1], c->fs[0], r[A0]);
        r[A1] += c->fs[0];
        if (!gsp_sub(c, r[A1], queue.end, 0)) {
            native::hit(final_slot);
            r[A1] = queue.first;
        }
        write_queue_position(c, queue.write, &SpeechState::tail, c->fs[1], r[A1]);
    } else native::hit(invalid_clip);
    r[A1] = load_field(c, stack_pointer(c), 1);
    set_stack_pointer(c, stack_pointer(c) + c->fs[1]);
    r[A0] = observed(c, valid ? 0 : ~0u);
    return true;
}

bool add_voice_if_silent(gsp_t *c)
{
    auto &r = c->r;
    const auto a1 = r[A1], a2 = r[A2], clip = r[A0];
    const auto [tail, head] = voice_queue_positions(c, true);
    const bool ready = !gsp_sub(c, head, tail, 0) && announcer_available(c, clip);
    r[A1] = a1;
    r[A2] = a2;
    if (ready) return add_voice(c); // The original falls through to ADD_VOICE.
    native::hit(voice_busy);
    r[A0] = observed(c, ~0u);
    return true;
}

bool enqueue_voice_clip(gsp_t *c, uint32_t clip)
{
    if (c->running_slice != GSP_DIRECT_TASK) {
        set_result_flags(c, clip);
        return call_cpp<add_voice>(c, {{A0, clip}});
    }
    if (clip > kLastQueuedClip || (clip & 0x80000000u)) {
        native::hit(invalid_clip);
        return true;
    }
    if (auto *state = commentary_state(c); state && state->tail.in(state->clips.size())) {
        state->clips[state->tail.index()] = static_cast<uint16_t>(clip);
        if (state->tail.advance(state->clips.size())) native::hit(final_slot);
        return true;
    }
    const auto slot = rd_long(c, queue.write);
    wr_word(c, slot, clip);
    const auto next = slot + 16;
    if (next == queue.end) native::hit(final_slot);
    wr_long(c, queue.write, next == queue.end ? queue.first : next);
    return true;
}

bool announce_rope_bounce(gsp_t *c)
{
    if (observed(c, draw_zero_to(c, 10))) return true;
    native::hit(rope_clip);
    c->r[A0] = observed(c, eq::sound::INTO_THE_ROPES);
    return call_cpp<add_voice_if_silent>(c);
}

namespace {
struct {
    uint32_t table, first_choice, repeat, last_stuff, names[7], repeat_dummy, repeat_wake, repeat_exists;
} speech;
struct {
    uint32_t get_up, get_up_wake, result, result_wake, win, lose, finishing_names, streak;
} match_voice;

void pick_speech(gsp_t *c, const SpeechLayout *layout, bool remember)
{
    auto &r = c->r;
    const bool standard_field = layout && c->fs[0] == 16;
    r[A3] = standard_field ? layout->row_bits : rd_word(c, r[A2] - 16);
    draw_zero_to(c, standard_field ? layout->last_row : rd_word(c, r[A2] - 32));
    if (remember) write_sound_task_word(c, speech.first_choice, &audio::SoundTasks::first_choice, r[A0]);
    const auto row_offset = unsigned_product(r[A0], r[A3], c->fs[1]);
    r[A0] = static_cast<uint32_t>(row_offset >> 32);
    r[A1] = static_cast<uint32_t>(row_offset);
    r[A1] = gsp_add(c, r[A1], r[A2], 0);
}

bool heard_recently(gsp_t *c, uint32_t clip)
{
    if (const auto *state = commentary_state(c); state && c->fs[0] == 16) {
        for (auto recent : state->history)
            if ((c->fe[0] ? gsp_sext(recent, 16) : recent) == clip) return true;
        return false;
    }
    for (unsigned i = 0; i < SpeechState::history_count; ++i)
        if (rd_word(c, last_voice + i * 16) == clip) return true;
    return false;
}

void remember_speech(gsp_t *c)
{
    if (auto *state = commentary_state(c); state && state->last_phrase.in(state->history.size())) {
        state->last_phrase.advance(state->history.size());
        state->history[state->last_phrase.index()] = static_cast<uint16_t>(c->r[A0]);
        return;
    }
    auto cursor = rd_long(c, last_voice_cursor) + 16;
    if (cursor == last_voice_cursor) cursor = last_voice;
    wr_long(c, last_voice_cursor, cursor);
    wr_word(c, cursor, c->r[A0]);
}

bool skip_repeated_speech(gsp_t *c)
{
    // SET_NO_MORE returns with the comparison's carry and the flags of -1.
    c->r[A0] = observed(c, ~0u);
    c->c = 1;
    return true;
}

bool personal_speech(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A1]);
    r[A5] *= 16;
    const auto index = ~r[A0]; // -1 through -7 select the wrestler-specific phrase tables.
    r[A1] = speech.names[index];
    if (index == 6) {
        r[A0] = read_audio_word(c, speech.repeat, &SpeechState::repeat);
        if (!r[A0]) {
            r[A9] = 80;
            if (!create(c, eq::game::REPEAT_MODE_PID, speech.repeat_dummy)) return false;
            r[A0] = 4;
        }
        write_audio_word(c, speech.repeat, &SpeechState::repeat, --r[A0]);
        r[A5] = r[A5] * 4 + r[A0] * 16;
        r[A1] = speech.names[6];
        r[A0] = read_sound_task_word(c, speech.repeat_exists, &audio::SoundTasks::repeat);
        if (r[A0]) set_process_ticks(c, r[A0], 80);
    }
    r[A0] = read_clip(c, sound_data::kPersonalSpeech[index], r[A1], r[A1] + r[A5]);
    r[A1] = restore_register(c);
    return true;
}

bool choose_speech(gsp_t *c, const SpeechLayout *layout)
{
    namespace S = eq::sound;
    auto &r = c->r;
    r[A4] = read_audio_word(c, speech.repeat, &SpeechState::repeat);
    const bool repeating = r[A4] != 0;
    if (repeating) {
        r[A0] = S::REPEAT_MODE;
        r[A3] = 16;
    } else {
        if (!roll_chance(c, r[A0])) return true;
        pick_speech(c, layout, true);
    }
    auto phrases = layout ? layout->phrases : ClipTable::none;
    auto base = r[A2];
    for (;;) {
        if (!repeating) {
            r[A0] = read_speech_word(c, phrases, base, r[A1]);
            r[A1] += 16;
        }
        if (r[A0] == S::END_GAME_STUFF) {
            const auto saved_table = r[A1];
            bool low = false;
            for (unsigned slot = eq::game::NUM_WRES; slot > 0 && !low; --slot) {
                low = static_cast<int32_t>(read_player_health(c, slot - 1)) < 40;
            }
            // The original PULL can narrow the speech-table pointer.
            r[A1] = c->fe[1] ? gsp_sext(saved_table, c->fs[1]) : gsp_zext(saved_table, c->fs[1]);
            set_result_flags(c, r[A1]);
            if (!low) { r[A1] += r[A3] - 16; continue; }
            r[A2] = speech.last_stuff;
            phrases = ClipTable::special_last_stuff;
            base = r[A2];
            pick_speech(c, find_speech(base), false);
            r[A0] = read_speech_word(c, phrases, base, r[A1]);
            r[A1] += 16;
            if (heard_recently(c, r[A0])) return skip_repeated_speech(c);
            r[A4] = 0;
            write_audio_word(c, speech.repeat, &SpeechState::repeat, 0);
        }
        const bool personal = r[A0] >= S::REPEAT_MODE && r[A0] != S::END_GAME_STUFF;
        if (personal && !call_cpp<personal_speech>(c)) return false;
        if (!heard_recently(c, r[A0])) break;
        if (personal) return skip_repeated_speech(c);
        r[A1] += r[A3] - 16;
    }
    remember_speech(c);
    if (!(r[B0 + 3] ? call_cpp<add_voice>(c) : call_cpp<add_voice_if_silent>(c))) return false;
    if (static_cast<int32_t>(r[A0]) < 0) return true;
    while ((r[A3] = gsp_sub(c, r[A3], 16, 0)) != 0) {
        r[A0] = observed(c, read_speech_word(c, phrases, base, r[A1]));
        r[A1] += 16;
        if (!r[A0]) break;
        if (!call_cpp<add_voice>(c)) return false;
    }
    return true;
}

bool request_speech(gsp_t *c)
{
    auto &r = c->r;
    if (auto *state = sound_task_state(c)) state->speech_table = r[A2];
    else wr_long(c, speech.table, r[A2]);
    for (int reg : {A0,A1,A2,A3}) push_word(c, r[reg]);
    const auto *layout = find_speech(r[A2]);
    const bool known_header = layout && layout->phrases != ClipTable::special_last_stuff;
    const auto reset = known_header && c->fs[0] == 16 ? layout->reset : rd_word(c, r[A2] - 80);
    if (reset) write_audio_word(c, speech.repeat, &SpeechState::repeat, 0);
    r[A3] = known_header ? clip_address(layout->crowd) : rd_long(c, r[A2] - 64);
    if (r[A3] && !call_cpp<play_crowd_response>(c)) return false;
    if (!choose_speech(c, layout)) return false;
    for (int reg : {A3,A2,A1,A0}) r[reg] = pop_word(c);
    return true;
}

bool request_if_silent(gsp_t *c)
{
    c->r[B0 + 3] = 0;
    return request_speech(c);
}

bool reversal_voice(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<stop_endless_sound>(c)) return false;
    save_register(c, r[A8]);
    r[A5] = observed(c, fighter_word(c, r[A8], FighterWord::character));
    // The original skips the pull as well as the voice for an invalid slot.
    if (static_cast<int32_t>(r[A5]) < 0) return true;
    if (gsp_sub(c, r[A5], 7, 0) == 0) return true;
    gsp_sub(c, r[A5], 8, 0);
    if (static_cast<int32_t>(r[A5]) > 8) return true;
    if (!call_cpp<request_if_silent>(c, {{A2, reversal_table}, {A0, 500}})) return false;
    r[A8] = restore_register(c);
    return true;
}

int get_up_voice(gsp_t *c)
{
    auto &r = c->r;
    if (draw_zero_to(c, 2)) r[A0] += 156;
    else {
        r[A5] = r[A9];
        if (!call_cpp<personal_speech>(c, {{A0, eq::sound::GIDDUP_MODE}})) return 1;
        remember_speech(c);
    }
    if (!call_cpp<add_voice_if_silent>(c)) return 1;
    return die(c, crowd.die);
}

bool queue_speech(gsp_t *c)
{
    c->r[B0 + 3] = ~0u;
    return request_speech(c);
}

int match_result_voice(gsp_t *c)
{
    auto &r = c->r;
    r[A9] ^= r[A8];
    r[A2] = r[A9] ? match_voice.lose : match_voice.win;
    r[A5] = fighter_word(c, r[A10], FighterWord::character);
    if (roll_chance(c, 200)) {
        const auto wrestler = r[A5];
        r[A5] = match_voice.finishing_names + wrestler * 32;
        r[A2] = wrestler < std::size(sound_data::kFinishingSpeech)
            ? clip_address(sound_data::kFinishingSpeech[wrestler]) : rd_long(c, r[A5]);
    } else {
        auto side = fighter_word(c, r[A10], FighterWord::roster_slot);
        r[A0] = rd_word(c, match_voice.streak + side * 16);
        if (static_cast<int32_t>(r[A0]) >= 4 && roll_chance(c, 200)) {
            roll_chance(c, 500);
            const bool below = 500 < c->r[A0];
            r[A2] = below ? eq::sound::CAN_ANYBODY_STOP_HIM : eq::sound::L_NO_ONE_CAN_TOUCH;
            if (!call_cpp<add_voice>(c, {{A0, r[A2]}})) return 1;
            return die(c, crowd.die);
        }
    }
    if (!call_cpp<queue_speech>(c, {{A0, 1000}})) return 1;
    return die(c, crowd.die);
}

int handle_commentary(gsp_t *c)
{
    for (const auto &event : events) {
        if (program_counter(c) == event.entry) return create_comment(c, event, c->r[A13], c->r[A10]) ? returns(c) : 1;
        if (program_counter(c) == event.start) return sleep(c, queue.sleep, event.delay, event.wake);
        if (program_counter(c) == event.wake) {
            if (event.speaker >= 0) c->r[A5] = c->r[A9];
            if (!call_cpp<request_if_silent>(c, {{A0, event.chance}, {A2, event.clips}})) return 1;
            return die(c, crowd.die);
        }
    }
    return 0;
}

int announce_lineup(gsp_t *c)
{
    auto &r = c->r;
    const auto intro = (rd_word(c, eq::gsp::HCOUNT) & 1) ? ClipTable::lineup_squared : ClipTable::lineup_matchup;
    const auto intro_table = clip_address(intro);
    r[A2] = intro_table;
    r[A3] = lineup.p1;
    r[A8] = lineup.p2;
    const auto players = rd_word(c, lineup.players);
    const auto name = [&](uint32_t slot, ClipTable clips) {
        Frame frame(c);
        r[A4] = slot;
        const auto table = clip_address(clips);
        r[A2] = table;
        r[A1] = table + rd_word(c, slot) * 16;
        return call_cpp<add_voice>(c, {{A0, read_clip(c, clips, table, r[A1])}});
    };
    if (!name(players & 1 ? lineup.p1 : lineup.p2, intro)) return 1;
    if (players == 3) {
        if (!name(lineup.p2, ClipTable::lineup_versus)) return 1;
    } else {
        const auto wrestler = [&](unsigned slot) { return wrestler_at_slot(c, lineup.roster + slot * 32); };
        if (!name(wrestler(1) + eq::plyr::WRESTLERNUM, ClipTable::lineup_versus)) return 1;
        for (unsigned slot = 2; slot <= 3; ++slot) {
            r[A4] = wrestler(slot);
            if (!r[A4]) break;
            if (slot == 3 || !wrestler(3)) {
                if (!call_cpp<add_voice>(c, {{A0, 0x133}})) return 1;
            }
            if (!name(r[A4] + eq::plyr::WRESTLERNUM, ClipTable::lineup_names)) return 1;
        }
    }
    return die(c, crowd.die);
}
} // namespace

bool reversal_voice_uses_guest(gsp_t *c, uint32_t wrestler)
{
    const auto slot = fighter_word(c, wrestler, FighterWord::character);
    return slot == 7 || slot > 8;
}

bool announce_hold_reversal(gsp_t *c)
{
    // A bad slot leaves A8 on the guest stack at RETS. Preserve that nonlocal return.
    if (reversal_voice_uses_guest(c, c->r[A8])) return call(c, reversal_entry);
    return call_cpp<reversal_voice>(c);
}

void bind_rope_commentary(const Symbols &s)
{
    for (size_t i = 0; i < std::size(sound_data::kClipTables); ++i)
        clip_addresses[i] = s(sound_data::kClipTables[i].symbol);
    climb_clips = s("CLIMB_ROPES");
    jump_clips = s("JUMP_ROPES");
    bind_voice_queue(s);
    bind_process_lists(s);
    bind_crowd_cheer(s);
    crowd = {s("crowd_dummy_exists"), s("CROWD_DUMMY"), s("DCSSOUND::CROWD_DUMMY.wake"), s("SUCIDE")};
    speech = {s("which_table"), s("which_one_first"), s("REPEAT_STATE"), s("SPECIAL_LAST_STUFF"),
              {s("GIVE_CREDIT_TO"), s("VERY_IMPRESSIVE_MOVE"), 0, s("IT_DOESNT_LOOK_GOOD_FOR"),
               s("VERY_IMPRESSIVE_MOVE_R"), s("GIDDUP_ALL"), s("ASCENDING_TABLE")},
              s("REPEAT_DUMMY"), s("DCSSOUND::REPEAT_DUMMY.wake"), s("repeat_mode_exists")};
    bind_life_data(s);
}

void bind_reversal_voice(const Symbols &s)
{
    bind_endless_sound(s);
    bind_rope_commentary(s);
    reversal_table = s("REVERSAL");
    reversal_entry = s("DO_REVERSAL");
}

bool request_rope_comment(gsp_t *c, uint32_t wrestler, RopeComment action, bool &answer)
{
    const bool climb = action == RopeComment::climb;
    c->r[A5] = rd_word(c, wrestler + (climb ? eq::plyr::WRESTLERNUM : eq::plyr::PLYRNUM));
    c->r[A2] = climb ? climb_clips : jump_clips;
    c->r[A0] = observed(c, 1000);
    const bool ok = call_cpp<request_if_silent>(c);
    answer = c->c != 0;  // the speech queue's answer: the carry the silent request leaves
    return ok;
}
bool request_rope_comment(gsp_t *c, uint32_t wrestler, RopeComment action)
{
    const bool climb = action == RopeComment::climb;
    c->r[A5] = rd_word(c, wrestler + (climb ? eq::plyr::WRESTLERNUM : eq::plyr::PLYRNUM));
    c->r[A2] = climb ? climb_clips : jump_clips;
    c->r[A0] = observed(c, 1000);
    return call_cpp<request_if_silent>(c);
}

void bind_round_commentary(const Symbols &s)
{
    bind_voice_queue(s);
    bind_process_lists(s);
    lineup.players = s("PSTATUS");
    match_voice.result = s("PROC_MATCH_OVER");
}

bool start_getup_comment(gsp_t *c)
{
    c->r[A9] = fighter_word(c, c->r[A13], FighterWord::character);
    return create(c, 0, match_voice.get_up);
}

void bind_getup_comment(const Symbols &s)
{
    match_voice.get_up = s("MAYBE_GIDDUP_PROC");
    bind_process_lists(s);
}

bool announce_match_result(gsp_t *c)
{
    c->r[A8] = 1u << (c->r[A0] & 31);
    c->r[A9] = rd_word(c, lineup.players);
    return create(c, eq::game::SOUND_PID, match_voice.result);
}

bool register_announcer_queue(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_reversal_voice(s);
    queue = {s("ANNOUNCE_VOICE"), s("CURRENT_ANN_QUEUE"), s("NEXT_ANN_QUEUE"), s("ANNOUNCE_QUEUE"),
             s("EOF_ANNOUNCE_QUEUE"),
             s("PRCSLP"), s("PRCLSP"), s("DCSSOUND::NO_RESET_QUEUE2.wake"), s("DCSSOUND::DO_TRIPLE_SOUND.wake")};
    lineup = {s("index1"), s("index2"), s("PSTATUS"), s("process_ptrs")};
    const auto intro = s("VINCE_START_GAME");
    match_voice = {s("MAYBE_GIDDUP_PROC"), s("DCSSOUND::MAYBE_GIDDUP_PROC.wake"), s("PROC_MATCH_OVER"),
                   s("DCSSOUND::PROC_MATCH_OVER.wake"), s("MATCH_OVER_DL"), s("MATCH_OVER"), s("WHICH_WRESTLER_TALKS"), s("p1winstreak")};
    const auto average_animation = s("CALL_ANI_AVERAGE_MOVE");
    bind_move_comments(s);
    if (!register_match_sounds(s)) return false;
    const auto conditional = s("ADD_IF_SILENT"), always = s("ADD_TO_QUEUE");
    const auto response = s("DO_CROWD_ANYWAY"), stop = s("FIND_AND_KILL_ENDLESS");
    const auto add = s("ADD_VOICE"), silent = s("IF_SILENT_ADD_VOICE"), ropes = s("MAYBE_BOUNCE_ROPE");
    if (!error.empty()) return false;
    for (const auto &event : events)
        for (auto address : {event.entry, event.start, event.wake})
            if (!register_native_entry(address, handle_commentary, event.process)) {
                error = "cannot register delayed commentary";
                return false;
            }
    for (auto addr : {queue.process, queue.voice_wake, queue.effect_wake}) {
        if (!register_native_entry(addr, announce, "ANNOUNCE_VOICE")) {
            error = "cannot register announcer process";
            return false;
        }
    }
    const std::pair<const char *, gsp_native_fn> calls[] = {
        {"DO_REVERSAL", [](gsp_t *c) { return reversal_voice(c) ? returns(c) : 1; }},
        {"MAYBE_GIDDUP", [](gsp_t *c) {
            return start_getup_comment(c) ? returns(c) : 1;
        }},
        {"MAYBE_GIDDUP_PROC", [](gsp_t *c) { return sleep(c, queue.sleep, 40, match_voice.get_up_wake); }},
        {"DCSSOUND::MAYBE_GIDDUP_PROC.wake", get_up_voice},
        {"REPEAT_DUMMY", [](gsp_t *c) {
            write_sound_task_word(c, speech.repeat_exists, &audio::SoundTasks::repeat, c->r[A14] = 1);
            return sleep(c, queue.sleep, c->r[A9], speech.repeat_wake);
        }},
        {"DCSSOUND::REPEAT_DUMMY.wake", [](gsp_t *c) {
            write_audio_word(c, speech.repeat, &SpeechState::repeat, c->r[A0] = 0);
            write_sound_task_word(c, speech.repeat_exists, &audio::SoundTasks::repeat, c->r[A14] = 0);
            c->z = 1;
            return die(c, crowd.die);
        }},
        {"CLEAR_SPEECH_REPEAT", [](gsp_t *c) { clear_speech_history(c); return returns(c); }},
        {"CALL_MATCH_OVER", [](gsp_t *c) {
            return announce_match_result(c) ? returns(c) : 1;
        }},
        {"PROC_MATCH_OVER", [](gsp_t *c) { return sleep(c, queue.sleep, 5, match_voice.result_wake); }},
        {"DCSSOUND::PROC_MATCH_OVER.wake", match_result_voice}
    };
    for (auto [name, fn] : calls)
        if (!register_native_entry(s(name), fn, name)) { error = name; return false; }
    if (!register_native_entry(conditional, [](gsp_t *c) { return request_if_silent(c) ? returns(c) : 1; }, "ADD_IF_SILENT") ||
        !register_native_entry(always, [](gsp_t *c) {
            return queue_speech(c) ? returns(c) : 1;
        }, "ADD_TO_QUEUE") ||
        !register_native_entry(average_animation, [](gsp_t *c) {
            return announce_animation_move(c) ? returns(c) : 1;
        }, "CALL_ANI_AVERAGE_MOVE") ||
        !register_native_entry(intro, announce_lineup, "VINCE_START_GAME") ||
        !register_native_entry(add, [](gsp_t *c){ return add_voice(c) ? returns(c) : 1; }, "ADD_VOICE") ||
        !register_native_entry(silent, [](gsp_t *c){ return add_voice_if_silent(c) ? returns(c) : 1; }, "IF_SILENT_ADD_VOICE") ||
        !register_native_entry(ropes, [](gsp_t *c){ return announce_rope_bounce(c) ? returns(c) : 1; }, "MAYBE_BOUNCE_ROPE") ||
        !register_native_entry(crowd.dummy, mark_crowd_clip, "CROWD_DUMMY") ||
        !register_native_entry(crowd.wake, end_crowd_clip, "CROWD_DUMMY wake") ||
        !register_native_entry(response, [](gsp_t *c) { return play_crowd_response(c) ? returns(c) : 1; }, "DO_CROWD_ANYWAY") ||
        !register_native_entry(stop, [](gsp_t *c){ return stop_endless_sound(c) ? returns(c) : 1; }, "FIND_AND_KILL_ENDLESS")) {
        error = "cannot register crowd or endless sound routines";
        return false;
    }
    return true;
}
} // namespace wwf::game

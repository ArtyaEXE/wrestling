// DCSSOUND.ASM allocates a track for a sound effect or replaces the first track with the lowest priority.
#include "game/fighter_motion.h"
#include "game/sound_effects.h"
#include "game/audio_state.h"
#include "game/animation_motion.h"
#include "game/lockup.h"
#include "game/match_sound_data.h"
#include "game/move_sound_data.h"
#include "game/sound_catalog.h"
#include "game/sound_channels.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
uint32_t sound_data::project_clip_word(const gsp_t *c, uint16_t word)
{
    return c->fe[0] ? gsp_sext(word, c->fs[0]) : gsp_zext(word, c->fs[0]);
}

uint32_t sound_data::read_clip(gsp_t *c, ClipTable table, uint32_t base, uint32_t address)
{
    if (c->fs[0] <= 16)
        if (const auto word = clip_word(table, base, address)) return project_clip_word(c, *word);
    // Preserve original field reads for extended legacy callers and malformed state.
    return rd_word(c, address);
}

namespace {
struct {
    uint32_t suppressed, legacy_catalog, defaults, wrestlers, after_trap;
    SoundChannels tracks;
    LockupHandlers lockup;
} effects;
native::Probe trapped("triple_sound: diagnostic trap 29"), muted("triple_sound: sounds off"),
    invalid("triple_sound: index out of the table"), empty("triple_sound: empty entry"),
    silent("triple_sound: no channel 1 call"), free_track("triple_sound: a free channel"),
    preempt("triple_sound: bumps the lowest priority"), outranked("triple_sound: outranked, not played"),
    random_table("table_sound: random sound table"), default_effect("wrtable_sound: use default"),
    no_effect("wrtable_sound: silent move");
native::Probe projected_sound("table_sound: explicit leap height");
native::Probe p_snd_default("moves (C++): WRSND: the default sound"), p_snd_none("moves (C++): WRSND: no sound");
native::Probe selected[] = {native::Probe("triple_sound: channel 1"), native::Probe("triple_sound: channel 2"),
                            native::Probe("triple_sound: channel 3"), native::Probe("triple_sound: channel 4")};

uint32_t sound_field(gsp_t *c, uint32_t value);

unsigned choose_track(gsp_t *c, uint32_t requested_priority)
{
    auto &r = c->r;
    const auto priority_at = [&](unsigned index) {
        return sound_field(c, effects.tracks.read(c, index, ChannelField::priority, c->fs[0]));
    };
    for (unsigned i = 0; i < effects.tracks.size(); ++i) {
        const auto priority = priority_at(i);
        r[A0] = priority;
        if (!priority) {
            native::hit(free_track);
            return i;
        }
    }
    unsigned lowest = 0;
    auto lowest_priority = priority_at(0);
    for (unsigned i = 1; i < effects.tracks.size(); ++i) {
        const auto priority = priority_at(i);
        r[A14] = priority;
        if (static_cast<int32_t>(priority) < static_cast<int32_t>(lowest_priority)) {
            lowest = i;
            lowest_priority = priority;
        }
    }
    r[A5] = lowest_priority;
    r[A6] = effects.tracks[lowest].allocation_entry;
    gsp_sub(c, requested_priority, lowest_priority, 0);
    if (static_cast<int32_t>(requested_priority) < static_cast<int32_t>(lowest_priority)) {
        native::hit(outranked);
        return unsigned(effects.tracks.size());
    }
    native::hit(preempt);
    return lowest;
}

struct EffectAllocation {
    uint32_t channel = 0, duration = 0;
    bool accepted = true;
};

bool allocate_effect(gsp_t *c, uint32_t request, EffectAllocation &allocation)
{
    auto &r = c->r;
    set_result_flags(c, request);
    if (static_cast<int32_t>(request) < 0) { native::hit(invalid); return true; }
    const auto clip = sound_data::command_index(request);
    const auto catalog_end = effects.legacy_catalog + sound_data::kCommandCount * 32;
    gsp_sub(c, effects.legacy_catalog + clip * 32, catalog_end, 0);
    if (clip >= sound_data::kCommandCount) { native::hit(invalid); return true; }

    const auto [settings, first_channel] = read_sound_command(c, clip);
    set_result_flags(c, settings);
    if (!settings) { native::hit(empty); return true; }
    const auto priority = settings >> 8;
    const auto duration = settings & 0xffu;
    r[A1] = priority;
    r[A4] = duration;
    r[A3] = first_channel;
    set_result_flags(c, first_channel);
    if (!first_channel) { native::hit(silent); return true; }
    const auto index = choose_track(c, priority);
    if (index == effects.tracks.size()) { allocation.accepted = false; return true; }

    native::hit(selected[index]);
    effects.tracks.write(c, index, ChannelField::priority, c->fs[0], priority);
    effects.tracks.write(c, index, ChannelField::duration, c->fs[0], duration);
    const auto command = index ? gsp_add(c, first_channel, index, 0) : first_channel;
    effects.tracks.write(c, index, ChannelField::sound, c->fs[0], command);
    const auto channel = index + 1;
    r[A2] = channel << 16;
    set_result_flags(c, r[A2]);
    if (!call_sound_word(c, command)) return false;
    allocation = {channel, duration};
    r[A14] = (channel << 16) | duration;
    set_result_flags(c, r[A14]);
    return true;
}

struct { uint32_t sleep, second, third, die; } bell;
constexpr unsigned bell_sound = 0xb1;
constexpr auto bell_interval = eq::display::TSEC / 3;

int start_bell(gsp_t *c)
{
    SoundEffectPlayback playback;
    if (!call_sound_effect(c, bell_sound, playback)) return 1;
    c->r[A14] = playback.channel;
    c->c = 0; // SRA of the packed compatibility result shifts a zero out of bit 15.
    wr_word(c, c->r[A13] + eq::mproc::PDATA, playback.channel);
    set_result_flags(c, bell_interval);
    return sleep(c, bell.sleep, bell_interval, bell.second);
}

template<bool Last> int repeat_bell(gsp_t *c)
{
    // channel_sound reuses the first strike's channel, including its priority and timeout.
    const auto channel = rd_word(c, c->r[A13] + eq::mproc::PDATA);
    c->r[A0] = bell_sound;
    c->r[A1] = channel;
    if (channel >= 1 && channel <= effects.tracks.size()) {
        const auto [settings, first_channel] = read_sound_command(c, bell_sound);
        const auto duration = settings & 0xffu;
        const auto priority = static_cast<uint32_t>(static_cast<int32_t>(settings) >> 8);
        const auto command = first_channel + channel - 1;
        effects.tracks.write(c, channel - 1, ChannelField::duration, c->fs[0], duration);
        effects.tracks.write(c, channel - 1, ChannelField::priority, c->fs[0], priority);
        effects.tracks.write(c, channel - 1, ChannelField::sound, c->fs[0], command);

        // Project the old channel_sound depth and the register values visible to the board.
        auto &r = c->r;
        const auto a2 = r[A2], a3 = r[A3], a4 = r[A4];
        constexpr unsigned channel_call_bits = 6 * 32;
        set_stack_pointer(c, stack_pointer(c) - channel_call_bits);
        r[A0] = effects.legacy_catalog + bell_sound * 32 + c->fs[0];
        r[A1] = 0;
        r[A2] = duration;
        r[A3] = r[A4] = command;
        c->c = 0;
        set_result_flags(c, command);
        if (!call_sound_word(c, command)) return 1;
        set_stack_pointer(c, stack_pointer(c) + channel_call_bits);
        r[A0] = bell_sound;
        r[A1] = channel;
        r[A2] = a2;
        r[A3] = a3;
        r[A4] = a4;
    } else gsp_sub(c, channel - 3, 1, 0);
    if (Last) return die(c, bell.die);
    set_result_flags(c, bell_interval);
    return sleep(c, bell.sleep, bell_interval, bell.third);
}

bool play_effect(gsp_t *c, uint32_t request, uint32_t diagnostic, LeapHeight *leap_height = nullptr,
                 SoundEffectPlayback *playback = nullptr, bool *accepted = nullptr)
{
    auto &r = c->r;
    if (!gsp_sub(c, diagnostic, 0x211, 0)) {
        native::hit(trapped);
        if (!try_complete_lockup(c, effects.lockup, effects.after_trap)) {
            // A guest handler may inspect or change A3 before the next sound.
            if (leap_height) publish_leap_height(c, *leap_height);
            if (!run_legacy_lockup(c, effects.after_trap)) return false;
            request = r[A0];
        }
    }
    // B3 is the original's visible sound-disable word.
    r[B0 + 3] = read_audio_word(c, effects.suppressed, &audio::Commentary::suppressed);
    set_result_flags(c, r[B0 + 3]);
    EffectAllocation allocation;
    if (r[B0 + 3]) {
        native::hit(muted);
        allocation.accepted = false;
    } else {
        r[A14] = 0;
        constexpr uint32_t register_count = A6 - A0 + 1;
        std::array<uint32_t, register_count> saved;
        std::copy_n(r + A0, saved.size(), saved.begin());
        // SNDSND still runs at the original depth visible to the sound-board interface.
        set_stack_pointer(c, stack_pointer(c) - register_count * 32);
        if (!allocate_effect(c, request, allocation)) return false;
        set_stack_pointer(c, stack_pointer(c) + register_count * 32);
        std::copy(saved.begin(), saved.end(), r + A0);
    }
    if (!allocation.accepted) { r[A14] = 0; c->z = 1; }
    c->c = allocation.accepted;
    if (accepted) *accepted = allocation.accepted;
    // The legacy queue sleeps for the request ID when it consumes an effect entry.
    if (playback) *playback = {allocation.channel, allocation.duration, request, allocation.accepted};
    return true;
}

bool play_effect_for_caller(gsp_t *c, uint32_t request, SoundEffectPlayback *playback)
{
    return play_effect(c, request, c->r[A3], nullptr, playback);
}

uint32_t sound_field(gsp_t *c, uint32_t value)
{
    return c->fe[0] ? gsp_sext(value, c->fs[0]) : gsp_zext(value, c->fs[0]);
}

struct MoveSoundSelection {
    uint32_t id;
    bool used_default;
};

MoveSoundSelection select_move_sound(gsp_t *c, uint32_t wrestler, uint32_t slot)
{
    const auto id = sound_field(c, sound_data::move_sound(wrestler, slot));
    if (static_cast<int32_t>(id) < 0) return {sound_field(c, sound_data::default_sound(slot)), true};
    return {id, false};
}

uint32_t resolve_table_sound(gsp_t *c, uint32_t sound)
{
    if (!(sound & sound_data::kRandomFlag)) return sound;
    const auto *options = sound_data::random_variants(sound ^ sound_data::kRandomFlag);
    if (!options) return 0;
    native::hit(random_table);
    const auto width = c->fs[1];
    const auto saved = saved_register_value(c, c->r[A2]);
    const auto index = draw_zero_to(c, options->count - 1, width + 32);
    c->r[A2] = saved;
    set_result_flags(c, saved);
    return sound_field(c, options->ids[index]);
}

bool play_table_effect(gsp_t *c, uint32_t sound, LeapHeight *leap_height)
{
    c->r[A0] = resolve_table_sound(c, sound);
    if (!leap_height || !leap_height->valid) return play_sound_effect(c);
    native::hit(projected_sound);
    return play_effect(c, c->r[A0], leap_height->value, leap_height);
}

bool play_table_effect_answer(gsp_t *c, uint32_t sound, LeapHeight *leap_height, bool &accepted)
{
    c->r[A0] = resolve_table_sound(c, sound);
    if (!leap_height || !leap_height->valid) return play_sound_effect_answer(c, accepted);
    native::hit(projected_sound);
    return play_effect(c, c->r[A0], leap_height->value, leap_height, nullptr, &accepted);
}

} // namespace

SoundCommandFields read_sound_command(gsp_t *c, uint32_t clip)
{
    const auto row = sound_data::sound_command(clip);
    if (c->fs[0] == 16) return {sound_field(c, row.priority_and_duration), sound_field(c, row.first_channel)};

    // The original post-increments by the field width. A wide read can reach
    // the following entry, or the default move sounds after the final command.
    const auto next = clip + 1 == sound_data::kCommandCount
        ? sound_data::SoundCommand{sound_data::default_sound(0), sound_data::default_sound(1)}
        : sound_data::sound_command(clip + 1);
    const uint32_t low = uint32_t(row.priority_and_duration) | (uint32_t(row.first_channel) << 16);
    const uint32_t high = uint32_t(next.priority_and_duration) | (uint32_t(next.first_channel) << 16);
    const auto words = uint64_t(low) | (uint64_t(high) << 32);
    return {sound_field(c, low), sound_field(c, static_cast<uint32_t>(words >> c->fs[0]))};
}

bool play_block_woosh(gsp_t *c)
{
    c->r[A0] = 0x16;
    set_result_flags(c, c->r[A0]);
    return call_cpp<play_sound_effect>(c);
}

bool play_sound_effect(gsp_t *c) { return play_effect(c, c->r[A0], c->r[A3]); }

bool play_sound_effect_answer(gsp_t *c, bool &accepted)
{
    return play_effect(c, c->r[A0], c->r[A3], nullptr, nullptr, &accepted);
}

bool call_sound_effect(gsp_t *c, uint32_t clip, SoundEffectPlayback &playback)
{
    return call_cpp<play_effect_for_caller>(c, {{A0, clip}}, 1, clip, &playback);
}

bool play_fixed_sound(gsp_t *c, uint32_t sound, unsigned saved_slots)
{
    const auto diagnostic = c->r[A3];
    // Board writes observe the original call depth, including arguments saved by the caller.
    const auto offset = 32 * saved_slots;
    set_stack_pointer(c, stack_pointer(c) - offset);
    bool ok;
    if (diagnostic == 0x211) {
        ok = call_cpp<play_sound_effect>(c, {{A0, sound}});
    } else {
        const Frame frame(c);
        c->r[A0] = sound;
        ok = play_effect(c, sound, diagnostic);
    }
    set_stack_pointer(c, stack_pointer(c) + offset);
    return ok;
}

bool play_sound_from_input_task(gsp_t *c, uint32_t sound)
{
    // Keep the original call frame when the diagnostic trap can observe it.
    if (c->running_slice != GSP_DIRECT_TASK || c->r[A3] == 0x211) {
        set_result_flags(c, sound);
        return call_cpp<play_sound_effect>(c, {{A0, sound}});
    }
    c->r[A0] = sound;
    return play_effect(c, sound, 0);
}

bool play_task_sound(gsp_t *c, uint32_t sound)
{
    const Frame frame(c);
    c->r[A0] = sound;
    return play_effect(c, sound, 0);
}

bool play_table_sound(gsp_t *c)
{
    return play_table_effect(c, c->r[A0], nullptr);
}

bool call_table_sound(gsp_t *c, uint32_t sound, LeapHeight *leap_height)
{
    // Keep the original CALLA depth for the random table and a possible diagnostic trap.
    const auto sp = stack_pointer(c);
    push_word(c, kGspBack);
    const bool ok = play_table_effect(c, sound, leap_height);
    if (ok) set_stack_pointer(c, sp);
    return ok;
}

bool call_table_sound_answer(gsp_t *c, uint32_t sound, LeapHeight *leap_height, bool &accepted)
{
    const auto sp = stack_pointer(c);
    push_word(c, kGspBack);
    const bool ok = play_table_effect_answer(c, sound, leap_height, accepted);
    if (ok) set_stack_pointer(c, sp);
    return ok;
}

// WRSND resolves a fixed wrestler and sound. A zero in the fallback row suppresses the call.
bool play_move_sound(gsp_t *c, uint32_t wrestler, uint32_t sound, LeapHeight *leap_height)
{
    const auto [id, used_default] = select_move_sound(c, wrestler, sound);
    set_result_flags(c, id);
    if (used_default) {
        native::hit(p_snd_default);
        if (!id) {
            native::hit(p_snd_none);
            c->r[A0] = id;
            return true;
        }
    }
    return call_table_sound(c, id, leap_height);
}

bool play_move_sound_answer(gsp_t *c, uint32_t wrestler, uint32_t sound, LeapHeight *leap_height,
                            bool &accepted)
{
    const auto [id, used_default] = select_move_sound(c, wrestler, sound);
    set_result_flags(c, id);
    if (used_default) {
        native::hit(p_snd_default);
        if (!id) {
            // No playback: the original leaves the previous carry, so that value is the answer.
            native::hit(p_snd_none);
            c->r[A0] = id;
            accepted = c->c != 0;
            return true;
        }
    }
    return call_table_sound_answer(c, id, leap_height, accepted);
}

// WRSNDXI preserves A0/A1 and leaves the selected sound's address projection for playback.
bool play_fighter_move_sound(gsp_t *c, uint32_t fighter, uint32_t sound)
{
    auto &r = c->r;
    const auto a0 = saved_register_value(c, r[A0]), a1 = saved_register_value(c, r[A1]);
    const auto wrestler = fighter_word(c, fighter, FighterWord::character);
    const auto [id, used_default] = select_move_sound(c, wrestler, sound);
    r[A14] = sound_data::kMoveSlots;
    r[A1] = gsp_add(c, (wrestler * sound_data::kMoveSlots + sound) * 16, effects.wrestlers, 0);
    if (used_default) r[A1] = effects.defaults + sound * 16;
    bool ok = true;
    if (id) {
        const auto saved_bits = 2 * c->fs[1];
        set_stack_pointer(c, stack_pointer(c) - saved_bits);
        set_result_flags(c, id);
        ok = call_table_sound(c, id);
        set_stack_pointer(c, stack_pointer(c) + saved_bits);
    }
    r[A1] = a1;
    r[A0] = a0;
    set_result_flags(c, a0);
    return ok;
}

bool play_wrestler_sound(gsp_t *c)
{
    auto &r = c->r;
    const auto a1 = saved_register_value(c, r[A1]), a4 = saved_register_value(c, r[A4]);
    const auto slot = r[A0] & 0x7fffu;
    const auto offset = slot * 16;
    const auto wrestler = fighter_word(c, r[A10], FighterWord::character);
    r[A2] = effects.wrestlers - effects.defaults;
    gsp_add(c, wrestler * gsp_zext(r[A2], c->fs[1]) + offset, effects.wrestlers, 0);
    const auto [id, used_default] = select_move_sound(c, wrestler, slot);
    if (used_default) {
        native::hit(default_effect);
        gsp_add(c, effects.defaults, offset, 0);
    }
    r[A1] = r[A0] = id;
    set_result_flags(c, id);
    if (id) {
        const auto saved_bits = 2 * c->fs[1];
        set_stack_pointer(c, stack_pointer(c) - saved_bits);
        // The original WRTable entry takes the direct effect path, even for a random-table ID.
        if (!call_cpp<play_sound_effect>(c)) return false;
        set_stack_pointer(c, stack_pointer(c) + saved_bits);
    } else native::hit(no_effect);
    r[A4] = a4;
    r[A1] = a1;
    set_result_flags(c, a1);
    return true;
}

bool stop_sound_channels(gsp_t *c)
{
    c->r[A0] = 0;
    c->z = 1;
    for (unsigned index = 0; index < effects.tracks.size(); ++index) {
        effects.tracks.write(c, index, ChannelField::duration, 16, 0);
        effects.tracks.write(c, index, ChannelField::priority, 16, 0);
        if (!call_sound_word(c, stop_channel_command(index + 1))) return false;
    }
    return true;
}

void bind_sound_effects(const Symbols &s)
{
    bind_sound_port(s);
    bind_random(s);
    effects = {s("SOUNDSUP"), s("triple_sndtab"),
               s("DEFAULT_SOUND_TABLE"), s("MASTER_SOUND_TABLE"), s("__blk261#okx"),
               bind_sound_channels(s), bind_lockup(s)};
}

bool register_sound_effects(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    const auto first = s("ring_bell");
    bell = {s("PRCSLP"), s("DCSSOUND::ring_bell.wake1"), s("DCSSOUND::ring_bell.wake2"), s("SUCIDE")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("triple_sound"), [](gsp_t *c) { return play_sound_effect(c) ? returns(c) : 1; }},
        {s("table_sound"), [](gsp_t *c) { return play_table_sound(c) ? returns(c) : 1; }},
        {s("wrtable_sound"), [](gsp_t *c) { return play_wrestler_sound(c) ? returns(c) : 1; }},
        {s("BLOCK_WOOSH"), [](gsp_t *c) { return play_block_woosh(c) ? returns(c) : 1; }}
    };
    if (!error.empty()) return false;
    if (!register_native_entry(first, start_bell, "ring_bell") ||
        !register_native_entry(bell.second, repeat_bell<false>, "ring_bell: second strike") ||
        !register_native_entry(bell.third, repeat_bell<true>, "ring_bell: third strike")) {
        error = "cannot register ring bell";
        return false;
    }
    for (const auto &[address, handler] : entries) if (!register_native_entry(address, handler, "sound effect")) {
        error = "cannot register sound effects";
        return false;
    }
    return true;
}
} // namespace wwf::game

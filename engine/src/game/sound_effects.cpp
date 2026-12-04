// DCSSOUND.ASM allocates a track for a sound effect or replaces the first track with the lowest priority.
#include "game/sound_effects.h"
#include "game/animation_motion.h"
#include "game/lockup.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>

namespace wwf::game {
namespace {
struct Track { uint32_t priority, duration, sound, entry; };
struct {
    uint32_t suppressed, table, end, random_tables, defaults, wrestlers, after_trap;
    std::array<Track, 4> tracks;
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

unsigned choose_track(gsp_t *c)
{
    auto &r = c->r;
    for (unsigned i = 0; i < effects.tracks.size(); ++i) {
        r[A0] = rd_word(c, effects.tracks[i].priority);
        if (!r[A0]) {
            native::hit(free_track);
            return i;
        }
    }
    unsigned lowest = 0;
    r[A5] = rd_word(c, effects.tracks[0].priority);
    for (unsigned i = 1; i < effects.tracks.size(); ++i) {
        r[A14] = rd_word(c, effects.tracks[i].priority);
        if (static_cast<int32_t>(r[A14]) < static_cast<int32_t>(r[A5])) {
            lowest = i;
            r[A5] = r[A14];
        }
    }
    r[A6] = effects.tracks[lowest].entry;
    gsp_sub(c, r[A1], r[A5], 0);
    if (c->n ^ c->v) {
        native::hit(outranked);
        return unsigned(effects.tracks.size());
    }
    native::hit(preempt);
    return lowest;
}

bool allocate_effect(gsp_t *c, bool &accepted)
{
    auto &r = c->r;
    set_result_flags(c, r[A0]);
    if (c->n) { native::hit(invalid); return true; }
    const auto row = effects.table + r[A0] * 32;
    gsp_sub(c, row, effects.end, 0);
    if (!c->c) { native::hit(invalid); return true; }

    const auto settings = rd_word(c, row);
    set_result_flags(c, settings);
    if (!settings) { native::hit(empty); return true; }
    r[A1] = settings >> 8;
    r[A4] = settings & 0xffu;
    r[A3] = rd_word(c, row + c->fs[0]);
    set_result_flags(c, r[A3]);
    if (!r[A3]) { native::hit(silent); return true; }
    const auto index = choose_track(c);
    if (index == effects.tracks.size()) { accepted = false; return true; }

    native::hit(selected[index]);
    const auto &track = effects.tracks[index];
    gsp_st(c, track.priority, 0, r[A1]);
    gsp_st(c, track.duration, 0, r[A4]);
    const auto command = index ? gsp_add(c, r[A3], index, 0) : r[A3];
    gsp_st(c, track.sound, 0, command);
    r[A2] = (index + 1) << 16;
    set_result_flags(c, r[A2]);
    if (!call_sound_word(c, command)) return false;
    r[A14] = (r[A2] & 0xffff0000u) | (r[A4] & 0xffffu);
    set_result_flags(c, r[A14]);
    return true;
}

struct { uint32_t sleep, second, third, die; } bell;
constexpr unsigned bell_sound = 0xb1;

int start_bell(gsp_t *c)
{
    if (!call_cpp<play_sound_effect>(c, {{A0, bell_sound}})) return 1;
    c->r[A14] = gsp_sra(c, c->r[A14], 16);
    wr_word(c, c->r[A13] + eq::mproc::PDATA, c->r[A14]);
    return sleep(c, bell.sleep, eq::display::TSEC / 3, bell.second);
}

template<bool Last> int repeat_bell(gsp_t *c)
{
    // channel_sound reuses the first strike's channel, including its priority and timeout.
    const auto channel = rd_word(c, c->r[A13] + eq::mproc::PDATA);
    c->r[A0] = bell_sound;
    c->r[A1] = channel;
    if (channel >= 1 && channel <= effects.tracks.size()) {
        const auto &track = effects.tracks[channel - 1];
        const auto row = effects.table + bell_sound * 32;
        const auto parameters = rd_word(c, row);
        const auto command = rd_word(c, row + 16) + channel - 1;
        wr_word(c, track.duration, parameters & 0xff);
        wr_word(c, track.priority, parameters >> 8);
        wr_word(c, track.sound, command);
        const auto saved = c->r[A3];
        if (!call_sound_word(c, command)) return 1;
        c->r[A3] = saved;
    }
    if (Last) return die(c, bell.die);
    return sleep(c, bell.sleep, eq::display::TSEC / 3, bell.third);
}

bool play_effect(gsp_t *c, uint32_t diagnostic, LeapHeight *leap_height = nullptr)
{
    auto &r = c->r;
    if (!gsp_sub(c, diagnostic, 0x211, 0)) {
        native::hit(trapped);
        if (!try_complete_lockup(c, effects.lockup, effects.after_trap)) {
            // A guest handler may inspect or change A3 before the next sound.
            if (leap_height) publish_leap_height(c, *leap_height);
            if (!run_legacy_lockup(c, effects.after_trap)) return false;
        }
    }
    // B3 is the original's visible sound-disable word.
    r[B0 + 3] = rd_word(c, effects.suppressed);
    set_result_flags(c, r[B0 + 3]);
    bool accepted = false;
    if (r[B0 + 3]) {
        native::hit(muted);
    } else {
        accepted = true;
        r[A14] = 0;
        constexpr uint32_t register_count = A6 - A0 + 1;
        std::array<uint32_t, register_count> saved;
        std::copy_n(r + A0, saved.size(), saved.begin());
        // SNDSND still runs at the original depth visible to the sound-board interface.
        r[SP] -= register_count * 32;
        if (!allocate_effect(c, accepted)) return false;
        r[SP] += register_count * 32;
        std::copy(saved.begin(), saved.end(), r + A0);
    }
    if (!accepted) { r[A14] = 0; c->z = 1; }
    c->c = accepted;
    return true;
}

uint32_t resolve_table_sound(gsp_t *c, uint32_t sound)
{
    if (!(sound & 0x1000u)) return sound;
    native::hit(random_table);
    const auto width = c->fs[1];
    const auto saved = c->fe[1] ? gsp_sext(c->r[A2], width) : gsp_zext(c->r[A2], width);
    const auto row = effects.random_tables + (sound ^ 0x1000u) * 32;
    const auto list = gsp_ld(c, row, 1);
    const auto entries = list + c->fs[0];
    const auto index = draw_zero_to(c, rd_word(c, list), width + 32);
    c->r[A2] = saved;
    set_result_flags(c, saved);
    return rd_word(c, entries + index * 16);
}

bool play_table_effect(gsp_t *c, uint32_t sound, LeapHeight *leap_height)
{
    c->r[A0] = resolve_table_sound(c, sound);
    if (!leap_height || !leap_height->valid) return play_sound_effect(c);
    native::hit(projected_sound);
    return play_effect(c, leap_height->value, leap_height);
}

} // namespace

bool play_block_woosh(gsp_t *c)
{
    c->r[A0] = 0x16;
    set_result_flags(c, c->r[A0]);
    return call_cpp<play_sound_effect>(c);
}

bool play_sound_effect(gsp_t *c) { return play_effect(c, c->r[A3]); }

bool play_fixed_sound(gsp_t *c, uint32_t sound, unsigned saved_slots)
{
    const auto diagnostic = c->r[A3];
    // Board writes observe the original call depth, including arguments saved by the caller.
    const auto offset = 32 * saved_slots;
    c->r[SP] -= offset;
    bool ok;
    if (diagnostic == 0x211) {
        ok = call_cpp<play_sound_effect>(c, {{A0, sound}});
    } else {
        const Frame frame(c);
        c->r[A0] = sound;
        ok = play_effect(c, diagnostic);
    }
    c->r[SP] += offset;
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
    return play_effect(c, 0);
}

bool play_task_sound(gsp_t *c, uint32_t sound)
{
    const Frame frame(c);
    c->r[A0] = sound;
    return play_effect(c, 0);
}

bool play_table_sound(gsp_t *c)
{
    return play_table_effect(c, c->r[A0], nullptr);
}

bool call_table_sound(gsp_t *c, uint32_t sound, LeapHeight *leap_height)
{
    // Keep the original CALLA depth for the random table and a possible diagnostic trap.
    const auto sp = c->r[SP];
    gsp_push(c, kGspBack);
    const bool ok = play_table_effect(c, sound, leap_height);
    if (ok) c->r[SP] = sp;
    return ok;
}

// WRSND resolves a fixed wrestler and sound. A zero in the fallback row suppresses the call.
bool play_move_sound(gsp_t *c, uint32_t wrestler, uint32_t sound)
{
    const auto row = effects.wrestlers + wrestler * 16 * (eq::sound_h::LAST_MOVE + 1);
    auto value = rd_word(c, row + sound * 16);
    set_result_flags(c, value);
    if (c->n) {
        native::hit(p_snd_default);
        value = rd_word(c, effects.defaults + sound * 16);
        set_result_flags(c, value);
        if (value == 0) {
            native::hit(p_snd_none);
            c->r[A0] = value;
            return true;
        }
    }
    return call_table_sound(c, value);
}

bool play_wrestler_sound(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A1]);
    save_register(c, r[A4]);
    const auto offset = (r[A0] & 0x7fffu) * 16;
    const auto wrestler = rd_word(c, r[A10] + eq::plyr::WRESTLERNUM);
    r[A2] = effects.wrestlers - effects.defaults;
    const auto row = gsp_add(c, wrestler * gsp_zext(r[A2], c->fs[1]) + offset, effects.wrestlers, 0);
    r[A0] = rd_word(c, row);
    if (static_cast<int32_t>(r[A0]) < 0) {
        native::hit(default_effect);
        r[A0] = rd_word(c, gsp_add(c, effects.defaults, offset, 0));
    }
    r[A1] = r[A0];
    set_result_flags(c, r[A0]);
    if (r[A0]) {
        if (!call_cpp<play_sound_effect>(c)) return false;
    } else native::hit(no_effect);
    r[A4] = restore_register(c);
    r[A1] = restore_register(c);
    return true;
}

bool stop_sound_channels(gsp_t *c)
{
    c->r[A0] = 0;
    c->z = 1;
    unsigned command = 994;
    for (const auto &track : effects.tracks) {
        wr_word(c, track.duration, 0);
        wr_word(c, track.priority, 0);
        if (!call_sound_word(c, command++)) return false;
    }
    return true;
}

void bind_sound_effects(const Symbols &s)
{
    bind_sound_port(s);
    bind_random(s);
    effects = {s("SOUNDSUP"), s("triple_sndtab"), s("triple_end"), s("__blk205#random_sound_tables"),
               s("DEFAULT_SOUND_TABLE"), s("MASTER_SOUND_TABLE"), s("__blk261#okx"),
               {{{s("chan1pri"), s("chan1dur"), s("chan1snd"), s("tsnd1")},
                 {s("chan2pri"), s("chan2dur"), s("chan2snd"), s("tsnd2")},
                 {s("chan3pri"), s("chan3dur"), s("chan3snd"), s("tsnd3")},
                 {s("chan4pri"), s("chan4dur"), s("chan4snd"), s("tsnd4")}}}, bind_lockup(s)};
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
    if (!gsp_native_register_entry(first, start_bell, "ring_bell") ||
        !gsp_native_register_entry(bell.second, repeat_bell<false>, "ring_bell: second strike") ||
        !gsp_native_register_entry(bell.third, repeat_bell<true>, "ring_bell: third strike")) {
        error = "cannot register ring bell";
        return false;
    }
    for (const auto &[address, handler] : entries) if (!gsp_native_register_entry(address, handler, "sound effect")) {
        error = "cannot register sound effects";
        return false;
    }
    return true;
}
} // namespace wwf::game

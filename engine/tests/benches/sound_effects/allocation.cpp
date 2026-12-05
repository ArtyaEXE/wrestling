#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/move_sound_data.h"
#include "game/sound_catalog.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include <array>
#include <cstring>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Priorities = std::array<uint32_t, 4>;
using Event = std::array<uint32_t, 11>;
constexpr const char *channel_priorities[] = {"chan1pri", "chan2pri", "chan3pri", "chan4pri"};
struct Events {
    std::vector<Event> writes;
    std::vector<std::array<uint32_t, 4>> errors;
    bool replace_request = false;
};
Events *observed;

void sound(void *user, int byte)
{
    const auto &c = *static_cast<gsp_t *>(user);
    observed->writes.push_back({uint32_t(byte), c.r[SP], c.r[A0], c.r[A1], c.r[A2], c.r[A3], c.r[A4], c.r[A5],
                                c.r[A6], c.r[A14], gsp_get_st(&c)});
}

int diagnostic(gsp_t *c)
{
    // BADTRAP saved two registers and called ERRORLOG after the trap stacked the interrupted PC and status.
    observed->errors.push_back({c->r[A1], c->r[A2], c->r[SP], rd_long(c, c->r[SP] + 128)});
    if (observed->replace_request) c->r[A0] = 2;
    return 0;
}

int check_move_sound_data(machine::Machine &reference, machine::Machine &candidate)
{
    auto &c = reference.cpu;
    const auto defaults = reference.symbol("DEFAULT_SOUND_TABLE"), master = reference.symbol("MASTER_SOUND_TABLE");
    const auto end = reference.symbol("table_sound");
    constexpr auto stride = sound_data::kMoveSlots * 16;
    if (!defaults || master - defaults != stride || end - master != sound_data::kWrestlerRows * stride) return 2;
    for (unsigned slot = 0; slot < sound_data::kMoveSlots; ++slot) {
        if (sound_data::default_sound(slot) != gsp_rd(&c, defaults + slot * 16, 16)) {
            std::fprintf(stderr, "default move sound differs at slot %u\n", slot);
            return 1;
        }
        for (unsigned wrestler = 0; wrestler < sound_data::kWrestlerRows; ++wrestler) {
            if (sound_data::move_sound(wrestler, slot) != gsp_rd(&c, master + wrestler * stride + slot * 16, 16)) {
                std::fprintf(stderr, "wrestler move sound differs at fighter %u slot %u\n", wrestler, slot);
                return 1;
            }
        }
    }
    const auto lists = reference.symbol("__blk205#random_sound_tables");
    const auto first_list = reference.symbol("__blk205#doink_hdbutt_l");
    if (!lists || first_list - lists != 32 * sound_data::kRandomVariants.size()) return 2;
    unsigned variants = 0;
    for (unsigned index = 0; index < sound_data::kRandomVariants.size(); ++index) {
        const auto *group = sound_data::random_variants(index);
        const auto address = gsp_rd(&c, lists + 32 * index, 32);
        if (!group || group->count != 1 + gsp_rd(&c, address, 16)) {
            std::fprintf(stderr, "random sound group %u has a different count\n", index);
            return 1;
        }
        for (unsigned choice = 0; choice < group->count; ++choice) {
            if (group->ids[choice] != gsp_rd(&c, address + 16 * (choice + 1), 16)) {
                std::fprintf(stderr, "random sound group %u differs at choice %u\n", index, choice);
                return 1;
            }
            ++variants;
        }
    }
    std::printf("%u move sound entries and %u choices across %zu random sound groups match the original\n",
                sound_data::kMoveSlots * (1 + sound_data::kWrestlerRows), variants, sound_data::kRandomVariants.size());
    return sound_bench::erase_move_sound_tables(candidate) ? 0 : 2;
}

int check_sound_catalog(machine::Machine &reference, machine::Machine &candidate)
{
    const auto first = reference.symbol("triple_sndtab"), end = reference.symbol("triple_end");
    if (!first || end - first != sound_data::kCommandCount * 32) return 2;
    auto &c = reference.cpu;
    unsigned views = 0;
    for (uint32_t id = 0; id < sound_data::kCommandCount; ++id) {
        const auto row = first + id * 32;
        const auto [settings, command] = sound_data::sound_command(id);
        if (settings != gsp_rd(&c, row, 16) || command != gsp_rd(&c, row + 16, 16)) {
            std::fprintf(stderr, "sound catalog differs at command %03x\n", id);
            return 1;
        }
        constexpr uint8_t widths[] = {1, 8, 16, 17, 24, 31, 32};
        for (auto width : widths) for (bool sign : {false, true}) {
            c.fs[0] = width;
            c.fe[0] = sign;
            const auto fields = read_sound_command(&c, id);
            if (fields.priority_and_duration != rd_word(&c, row) || fields.first_channel != rd_word(&c, row + width)) {
                std::fprintf(stderr, "sound command %03x differs at width %d signed %d\n", id, width, sign);
                return 1;
            }
            ++views;
        }
    }
    std::printf("%u sound catalog entries and %u field reads matched the original\n", sound_data::kCommandCount, views);
    return sound_bench::erase_sound_catalog(candidate) ? 0 : 2;
}

int check_bell(machine::Machine &ref, machine::Machine &port)
{
    const auto initial = ref.ram;
    std::string error;
    // Each free channel, a tie between occupied channels, a rejected sound and mute.
    constexpr unsigned channels[] = {1, 2, 3, 4, 1, 0, 0};
    constexpr uint32_t bell = 0xb1;
    const auto bell_row = ref.symbol("triple_sndtab") + bell * 32;
    const auto settings = gsp_rd(&ref.cpu, bell_row, 16);
    const auto command = gsp_rd(&ref.cpu, bell_row + 16, 16);
    const auto priority = settings >> 8, duration = settings & 0xffu;
    for (unsigned scenario = 0; scenario < std::size(channels); ++scenario) {
        const auto expected = channels[scenario];
        sound_bench::Output output[2];
        std::array<uint32_t, 3> statuses[2];
        for (auto *m : {&ref, &port}) {
            gsp_native_clear();
            m->ram = initial;
            if (m->cpu.audio_ram_base)
                m->gameplay_audio.restore(m->cpu.audio_ram_base, initial.data() + (m->cpu.audio_ram_base - machine::kRamBase) / 8);
            game_ram_bytes = m->ram.data();
            auto &c = m->cpu;
            const auto sym = [&](const char *name) { return m->symbol(name); };
            if (m == &port && !register_sound_effects(sym, error)) return 2;
            gsp_set_st(&c, 0x30);
            for (auto &reg : c.r) reg = 0;
            c.r[SP] = eq::sys::STCKST;
            c.r[A13] = sym("SPRCSTR");
            auto &traffic = output[m == &port];
            traffic.attach(*m);
            sound_bench::prepare(*m);
            for (unsigned i = 0; i < std::size(channel_priorities); ++i) {
                const auto occupied = scenario == 4 ? priority : priority + 1;
                wr_word(&c, sym(channel_priorities[i]), i == scenario ? 0 : occupied);
            }
            wr_word(&c, sym("SOUNDSUP"), scenario == 6);
            const uint32_t entries[] = {sym("ring_bell"), sym("DCSSOUND::ring_bell.wake1"), sym("DCSSOUND::ring_bell.wake2")};
            const auto sleep = sym("PRCSLP"), die = sym("SUCIDE");
            if (!entries[0] || !entries[1] || !entries[2] || !sleep || !die) return 2;
            for (unsigned phase = 0; phase < std::size(entries); ++phase) {
                const bool last = phase + 1 == std::size(entries);
                const auto stop = last ? die : sleep;
                if (phase) {
                    // A different sound can take the channel while the bell is asleep.
                    for (auto name : channel_priorities) wr_word(&c, sym(name), priority + 2);
                }
                if (!gsp_run_until(&c, entries[phase], stop) || c.pc != stop ||
                    rd_word(&c, c.r[A13] + eq::mproc::PDATA) != expected ||
                    traffic.writes.size() != (expected ? 2 * (phase + 1) : 0) ||
                    c.r[SP] != eq::sys::STCKST - (last ? 0 : 32) ||
                    (!last && (rd_long(&c, c.r[SP]) != entries[phase + 1] || c.r[A0] != eq::display::TSEC / 3))) {
                    std::fprintf(stderr, "bell scenario %u phase %u build %u expected channel %u, got %u\n",
                                 scenario, phase, m == &port, expected, c.r[A14]);
                    return 1;
                }
                statuses[m == &port][phase] = gsp_get_st(&c);
                if (expected) {
                    constexpr const char *durations[] = {"chan1dur", "chan2dur", "chan3dur", "chan4dur"};
                    constexpr const char *sounds[] = {"chan1snd", "chan2snd", "chan3snd", "chan4snd"};
                    if (rd_word(&c, sym(channel_priorities[expected - 1])) != priority ||
                        rd_word(&c, sym(durations[expected - 1])) != duration ||
                        rd_word(&c, sym(sounds[expected - 1])) != command + expected - 1) {
                        std::fprintf(stderr, "bell scenario %u phase %u changed the selected channel settings\n", scenario, phase);
                        return 1;
                    }
                }
                if (!last) gsp_pop(&c);
            }
        }
        const bool same_state = machine_comparison::same(ref, port);
        if (output[0].writes != output[1].writes || statuses[0] != statuses[1] || !same_state) {
            for (size_t i = 0; i < output[0].writes.size(); ++i) {
                const auto &original = output[0].writes[i], &candidate = output[1].writes[i];
                if (original != candidate) {
                    std::fprintf(stderr, "bell byte %zu: expected %02x SP=%08x A14=%08x, got %02x SP=%08x A14=%08x\n",
                                 i, original[0], original[1], original[2], candidate[0], candidate[1], candidate[2]);
                    break;
                }
            }
            for (size_t i = 0; i < statuses[0].size(); ++i) if (statuses[0][i] != statuses[1][i]) {
                std::fprintf(stderr, "bell phase %zu status: expected %08x, got %08x\n",
                             i, statuses[0][i], statuses[1][i]);
            }
            std::fprintf(stderr, "bell scenario %u board writes or state differed\n", scenario);
            return 1;
        }
    }
    std::printf("%zu bell lifetimes matched, including both repeats, channel settings and board writes\n", std::size(channels));
    return 0;
}
}

int check_allocation()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!b.bind_gameplay_audio(error)) return 2;
    if (const int result = check_move_sound_data(a, b)) return result;
    if (const int result = check_sound_catalog(a, b)) return result;
    const auto table = a.symbol("triple_sndtab"), limit = (a.symbol("triple_end") - table) / 32;
    const auto first_list = a.symbol("__blk205#doink_hdbutt_l"), lists = a.symbol("__blk205#random_sound_tables");
    if (!first_list || !lists || first_list <= lists) return 2;
    uint32_t playable = 0;
    for (uint32_t id = 1; id < limit; ++id) {
        if (gsp_rd(&a.cpu, table + id * 32, 16) && gsp_rd(&a.cpu, table + id * 32 + 16, 16)) { playable = id; break; }
    }
    if (!playable) return 2;
    const uint32_t priority = gsp_rd(&a.cpu, table + 32 * playable, 16) >> 8;
    unsigned cases = 0, writes = 0, diagnostics = 0, sound_stack_checks = 0, result_checks = 0;
    auto compare = [&](const char *name, uint32_t id, unsigned mode, const Priorities &priorities, unsigned seed,
                       bool hook = true, bool explicit_result = false) {
        Events events[2];
        SoundEffectPlayback result{~0u, ~0u, ~0u, false};
        constexpr uint32_t stack_seed = 0x42ea7100;
        for (auto *m : {&a, &b}) {
            auto sym = [&](const char *s) { return m->symbol(s); };
            gsp_native_clear(); game_ram_bytes = m->ram.data(); auto &c = m->cpu;
            gsp_set_st(&c, (mode & 32 ? 0x28u : mode & 1 ? 0xf0000030u : 0x10u) | (mode & 16 ? 16u << 6 : 0));
            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xb9402000u + 31 * i;
            c.r[SP] = eq::sys::STCKST; c.r[A0] = id; c.r[A3] = mode & 4 ? 0x211 : 0x210;
            c.r[A10] = sym("SPRCSTR");
            wr_word(&c, c.r[A10] + eq::plyr::WRESTLERNUM, seed % sound_data::kWrestlerRows);
            const bool check_sound_stack = m == &b && std::strcmp(name, "wrtable_sound") == 0;
            const auto first_saved = eq::sys::STCKST - 32 - c.fs[1];
            if (check_sound_stack) {
                gsp_wr(&c, first_saved, c.fs[1], 0x4291);
                gsp_wr(&c, first_saved - c.fs[1], c.fs[1], 0x4273);
            }
            m->hcount_seed = seed * 29 + 1;
            wr_long(&c, sym("RAND"), seed * 0x986432u + 37);
            wr_word(&c, sym("SOUNDSUP"), mode & 2 ? 0x8000 : 0);
            wr_long(&c, sym("_sound_addr"), eq::sys::SOUND);
            wr_long(&c, sym("_soundirq_addr"), eq::sys::SOUNDIRQ);
            unsigned index = 0;
            for (auto key : channel_priorities)
                wr_word(&c, sym(key), priorities[index++]);
            if (!hook) for (unsigned i = 0; i < 7; ++i)
                wr_long(&c, eq::sys::STCKST - (i + 2) * 32, stack_seed + i);
            observed = &events[m == &b]; m->user = &c; m->sound_byte = sound;
            observed->replace_request = explicit_result && (mode & 4);
            if (m == &b && !register_sound_effects(sym, error)) return 2;
            if (hook && !gsp_native_register(sym("ERRORLOG"), 1, diagnostic, "capture trap 29")) return 2;
            const auto entry = sym(name);
            const auto traps = c.traps, dispatches = c.sync_dispatches;
            if (m == &b && explicit_result) {
                if (!call_sound_effect(&c, id, result)) return 1;
            } else {
                if (!call(&c, entry)) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
            }
            if (check_sound_stack) {
                if (gsp_rd(&c, first_saved, c.fs[1]) != 0x4291 || gsp_rd(&c, first_saved - c.fs[1], c.fs[1]) != 0x4273) {
                    std::fprintf(stderr, "wrestler sound wrote a saved register slot, mode %u fighter %u sound %u\n", mode, seed, id);
                    return 1;
                }
                ++sound_stack_checks;
            }
            if (!hook) {
                if (c.traps != traps + bool(mode & 4) || (m == &b && c.sync_dispatches != dispatches + 1)) return 1;
                // In the muted reference path the trap can leave its frame in the unused sound slots.
                const bool check_slots = m == &b || (mode & 6) != 6;
                for (unsigned i = 0; check_slots && i < 7; ++i) {
                    const auto expected = (m == &b || (mode & 2)) ? stack_seed + i : c.r[A0 + i];
                    if (rd_long(&c, eq::sys::STCKST - (i + 2) * 32) != expected) {
                        std::fprintf(stderr, "effect save slot %u changed in build %u, mode %u\n", i, m == &b, mode);
                        return 1;
                    }
                }
            }
        }
        if (explicit_result) {
            const auto expected = a.cpu.r[A14];
            if (result.channel != expected >> 16 || result.duration != (expected & 0xffu) ||
                result.queue_ticks != a.cpu.r[A0] || result.accepted != bool(a.cpu.c)) {
                std::fprintf(stderr, "sound result id %08x mode %u expected %u/%u/%u/%u, got %u/%u/%u/%u\n", id, mode,
                             expected >> 16, expected & 0xffu, a.cpu.r[A0], a.cpu.c,
                             result.channel, result.duration, result.queue_ticks, result.accepted);
                return 1;
            }
            ++result_checks;
        }
        if (!machine_comparison::same(a, b) || events[0].writes != events[1].writes ||
            events[0].errors != events[1].errors || a.cmos != b.cmos ||
            a.sound.reply_count != b.sound.reply_count || a.sound.high != b.sound.high || a.sound.have_high != b.sound.have_high ||
            !std::equal(std::begin(a.sound.replies), std::end(a.sound.replies), std::begin(b.sound.replies))) {
            std::fprintf(stderr, "%s id %08x mode %u seed %u flags %08x/%08x writes %zu/%zu errors %zu/%zu\n", name,
                         id, mode, seed, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu), events[0].writes.size(),
                         events[1].writes.size(), events[0].errors.size(), events[1].errors.size());
            return 1;
        }
        if (id == playable && !(mode & 34) && priorities == Priorities{priority, priority, priority, priority}) {
            if (events[0].writes.size() != 2 || a.cpu.r[A14] >> 16 != 1) return 2;
        }
        if ((mode & 4) && hook) {
            if (events[0].errors.size() != 1 || events[0].errors[0][1] != 9 ||
                events[0].errors[0][3] != a.symbol("__blk261#okx")) return 2;
        }
        writes += unsigned(events[0].writes.size());
        diagnostics += unsigned(events[0].errors.size());
        ++cases;
        return 0;
    };
    for (uint32_t id = 0; id <= limit; ++id)
        if (int rc = compare("triple_sound", id, 1, {}, 0)) return rc;
    for (uint32_t id : {~0u, limit + 1, 0x80000000u, playable, playable | 0x08000000u})
        for (unsigned mode = 0; mode < 8; ++mode) {
            for (unsigned channel = 0; channel < 4; ++channel) {
                Priorities occupied = {priority + 1, priority + 1, priority + 1, priority + 1};
                for (auto low : {0u, priority, priority + 1, 0xffffu}) {
                    occupied[channel] = low;
                    if (int rc = compare("triple_sound", id, mode, occupied, 1)) return rc;
                }
            }
        }
    for (unsigned mode : {0u, 1u, 32u, 33u}) {
        for (const auto &tied : {Priorities{priority, priority, priority, priority},
                                 Priorities{priority + 1, priority, priority, priority},
                                 Priorities{0, 0, priority, 0}, Priorities{1, 0, 0, 0}})
            if (int rc = compare("triple_sound", playable, mode, tied, 3)) return rc;
    }
    for (uint32_t list = 0; list < (first_list - lists) / 32; ++list)
        for (unsigned seed = 0; seed < 8; ++seed)
            if (int rc = compare("table_sound", 0x1000 + list, 1, {}, seed)) return rc;
    const auto moves = (a.symbol("MASTER_SOUND_TABLE") - a.symbol("DEFAULT_SOUND_TABLE")) / 16;
    for (unsigned fighter = 0; fighter < sound_data::kWrestlerRows; ++fighter) for (unsigned move = 0; move < moves; ++move)
        for (unsigned mode : {0u, 1u, 16u, 17u})
            if (int rc = compare("wrtable_sound", move | (mode & 16 ? 0x8000u : 0), mode, {}, fighter)) return rc;
    for (auto name : {"table_sound", "BLOCK_WOOSH"})
        for (unsigned mode = 0; mode < 8; ++mode)
            if (int rc = compare(name, playable, mode, {}, 3)) return rc;
    for (unsigned mode = 0; mode < 8; ++mode)
        if (int rc = compare("triple_sound", playable, mode, {}, 0, false)) return rc;
    for (auto id : {0u, playable, limit}) for (unsigned mode : {1u, 3u, 5u, 7u})
        for (const auto &priorities : {Priorities{1, 1, 0, 0}, Priorities{255, 255, 255, 255}})
            if (int rc = compare("triple_sound", id, mode, priorities, 0, true, true)) return rc;
    std::printf("%u effect calls, %u sound board writes and %u diagnostic traps matched\n", cases, writes, diagnostics);
    std::printf("%u explicit playback results matched, including requests changed by a diagnostic handler\n", result_checks);
    std::printf("%u wrestler sound calls left both saved register slots intact\n", sound_stack_checks);
    return writes && diagnostics && sound_stack_checks ? check_bell(a, b) : 2;
}

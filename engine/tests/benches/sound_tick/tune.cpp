#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/sound_tick.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Write = std::array<uint32_t, 7>;
struct Bus { gsp_t *cpu; std::vector<Write> writes; };
void observe(void *user, int byte)
{
    auto &bus = *static_cast<Bus *>(user);
    auto &c = *bus.cpu;
    bus.writes.push_back({uint32_t(byte), c.r[SP], c.r[A0], c.r[A1], c.r[A2], c.r[A3], gsp_get_st(&c)});
}

const char *const priorities[] = {"chan1pri", "chan2pri", "chan3pri", "chan4pri"};
const char *const durations[] = {"chan1dur", "chan2dur", "chan3dur", "chan4dur"};
const char *const scripts[] = {"chan1scp", "chan2scp", "chan3scp", "chan4scp"};

int check_channel_state(machine::Machine &reference, machine::Machine &candidate)
{
    const auto base = reference.symbol("chan1ram");
    const auto start = (base - machine::kRamBase) / 8;
    constexpr auto bytes = audio::GameplayAudio::bytes;
    const auto end = base + bytes * 8;
    std::fill_n(candidate.ram.begin() + start, bytes, uint8_t{0x5a});
    unsigned fields = 0;
    for (uint32_t addr = base - 31; addr < end + 8; ++addr) {
        for (int width : {1, 7, 8, 11, 15, 16, 19, 24, 31, 32}) {
            const auto value = addr * 0x527da4f3u ^ unsigned(width);
            game_ram_bytes = reference.ram.data();
            gsp_wr(&reference.cpu, addr, width, value);
            const auto expected = gsp_rd(&reference.cpu, addr, width);
            game_ram_bytes = candidate.ram.data();
            gsp_wr(&candidate.cpu, addr, width, value);
            if (expected != gsp_rd(&candidate.cpu, addr, width)) {
                std::fprintf(stderr, "Sound channel field differs at %08x width %d\n", addr, width);
                return 1;
            }
            ++fields;
        }
    }
    for (auto *m : {&reference, &candidate}) m->cpu.r[SP] = eq::sys::STCKST;
    if (!machine_comparison::same(reference, candidate) ||
        !std::all_of(candidate.ram.begin() + start, candidate.ram.begin() + start + bytes,
                     [](uint8_t byte) { return byte == 0x5a; })) {
        std::fputs("Sound channel projection differs or updated the old RAM\n", stderr);
        return 1;
    }
    std::string error;
    const char *path = "sound_channels.state";
    for (auto *source : {&reference, &candidate}) {
        if (!source->save_state(path)) return 2;
        for (bool cpp : {false, true}) {
            machine::Machine replay;
            if (!replay.init("../../xlat", error) || (cpp && !replay.bind_gameplay_audio(error)) ||
                !replay.load_state(path)) return 2;
            if (!machine_comparison::same(reference, replay)) {
                std::fputs("Sound channel snapshot projection differs\n", stderr);
                return 1;
            }
        }
    }
    std::remove(path);
    std::printf("%u legacy sound fields matched without using old channel RAM, with four FWM3 save/load combinations\n", fields);
    return 0;
}

void program(gsp_t *c, uint32_t script, unsigned kind, unsigned player, bool high)
{
    uint32_t pos = script;
    auto word = [&](uint32_t value) { wr_word(c, pos, value); pos += 16; };
    auto byte = [&](uint32_t value) { gsp_wr(c, pos, 8, value); pos += 8; };
    wr_word(c, script - 96, 3);
    wr_word(c, script - 72, 1);
    wr_word(c, script - 48, 3);
    wr_word(c, script - 24, player);
    wr_word(c, script - 8, 0);
    if (kind == 0) { word(3); return; }
    if (kind == 1) { word(0x0204); word(3); return; }
    if (kind == 2 || kind == 3) {
        word(kind == 2 ? 0x0302 : 0x0402); // Rewrites the next packet as END or SLEEP 0.
        word(0x9901);
        return;
    }
    if (kind == 4) { word(0xab07); return; } // The seventh table slot is the actual SNDSND address.
    if (kind == 7) { word(114); return; } // An out-of-table slot points to set_volume.
    word(0x1101 + (player << 8));
    word(0x5505);
    byte(high ? 0xf5 : 0x45);
    word(0x3601);
    word(kind == 5 ? 0x0104 : 0x0204);
    word(0x6701);
    word(3);
}
}

int check_tune()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!b.bind_gameplay_audio(error)) return 2;
    if (const int rc = check_channel_state(a, b)) return rc;
    const auto table = b.symbol("tune_commands");
    if (!sound_bench::erase_sound_table(b, table, table + 5 * 32)) return 2;
    unsigned cases = 0, writes = 0, ticks = 0;
    for (unsigned kind = 0; kind < 8; ++kind) for (unsigned variant = 0; variant < 32; ++variant)
        for (bool direct : {false, true}) {
            const auto active = variant % 4;
            Bus buses[] = {{&a.cpu, {}}, {&b.cpu, {}}};
            for (auto *m : {&a, &b}) {
                auto &c = m->cpu;
                gsp_native_clear(); game_ram_bytes = m->ram.data();
                auto sym = [&](const char *name) { return m->symbol(name); };
                m->hcount_seed = 11;
                m->sound.reply_count = m->sound.have_high = m->sound.high = 0;
                std::fill(std::begin(m->sound.replies), std::end(m->sound.replies), 0);
                m->user = &buses[m == &b]; m->sound_byte = observe;
                gsp_set_st(&c, variant & 4 ? 0xf0000010 : 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x6b30000 + i;
                c.r[SP] = eq::sys::STCKST;
                wr_word(&c, sym("SOUNDSUP"), variant & 16);
                wr_long(&c, sym("_sound_addr"), eq::sys::SOUND);
                wr_long(&c, sym("_soundirq_addr"), eq::sys::SOUNDIRQ);
                wr_word(&c, sym("vincedur"), 1);
                wr_word(&c, sym("randydur"), variant & 8 ? 0x8000 : 2);
                wr_word(&c, sym("howarddur"), variant & 4 ? 0xffff : 0);
                for (unsigned ch = 0; ch < 4; ++ch) {
                    const auto script = sym("SPRCSTR") + ch * eq::mproc::SPRCSIZ + 128;
                    program(&c, script, kind, ch + 1, variant & 8);
                    wr_word(&c, sym(priorities[ch]), 11 + ch);
                    wr_word(&c, sym(durations[ch]), (variant & 8) || ch == active ? 1 : ch);
                    wr_long(&c, sym(scripts[ch]), ch == active || (variant & 4) ? script : 0);
                    if (ch == active) { c.r[A0] = sym(priorities[ch]); c.r[A1] = script; }
                }
            }
            for (unsigned step = 0; step < (direct ? 1u : 5u); ++step) {
                for (auto *m : {&a, &b}) {
                    gsp_native_clear(); game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *name) { return m->symbol(name); };
                    auto entry = sym(direct ? "do_tune_commands" : "snd_update");
                    if (m == &b && !register_sound_tick(sym, error)) return 2;
                    if (!call(&m->cpu, entry) || (m == &b && !gsp_native_find(entry)->calls)) return m == &b ? 1 : 2;
                }
                if (!machine_comparison::same(a, b) || buses[0].writes != buses[1].writes ||
                    a.sound.reply_count != b.sound.reply_count || a.sound.high != b.sound.high || a.sound.have_high != b.sound.have_high ||
                    !std::equal(std::begin(a.sound.replies), std::end(a.sound.replies), std::begin(b.sound.replies))) {
                    std::fprintf(stderr, "tune kind %u variant %u direct %d step %u flags %08x/%08x writes %zu/%zu\n",
                                 kind, variant, int(direct), step, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu),
                                 buses[0].writes.size(), buses[1].writes.size());
                    return 1;
                }
                ++ticks;
            }
            writes += unsigned(buses[0].writes.size());
            ++cases;
        }
    // With an 8-bit duration only the low byte is read and written, even on underflow.
    for (unsigned flags : {0x08u, 0x28u}) for (uint32_t duration : {0u, 1u, 2u, 0x80u, 0xffu}) {
        for (auto *m : {&a, &b}) {
            auto sym = [&](const char *s) { return m->symbol(s); };
            auto &c = m->cpu;
            gsp_native_clear(); game_ram_bytes = m->ram.data();
            gsp_set_st(&c, flags); c.r[SP] = eq::sys::STCKST;
            for (unsigned ch = 0; ch < 4; ++ch) {
                wr_word(&c, sym(durations[ch]), 0xa500 | duration);
                wr_word(&c, sym(priorities[ch]), 0xa5ff);
                wr_long(&c, sym(scripts[ch]), 0);
            }
            if (m == &b && !register_sound_tick(sym, error)) return 2;
            if (!call(&c, sym("snd_update"))) return 2;
        }
        if (!machine_comparison::same(a, b)) return 1;
        ++cases; ++ticks;
    }
    // A dispatch word that is not executable faults at the original target with the caller's stack intact.
    for (auto *m : {&a, &b}) {
        auto sym = [&](const char *s) { return m->symbol(s); };
        auto &c = m->cpu;
        gsp_native_clear(); game_ram_bytes = m->ram.data();
        gsp_set_st(&c, 0x30); c.r[SP] = eq::sys::STCKST;
        c.r[A1] = sym("SPRCSTR");
        wr_word(&c, c.r[A1], 6);
        if (m == &b && !register_sound_tick(sym, error)) return 2;
        if (call(&c, sym("do_tune_commands")) || !c.stop) return 2;
    }
    if (a.cpu.fault_pc != b.cpu.fault_pc || !machine_comparison::same(a, b)) return 1;
    ++cases; ++ticks;
    // Clear the attract sound fields, leaving the fourth channel's last command intact.
    for (auto *m : {&a, &b}) {
        gsp_native_clear(); game_ram_bytes = m->ram.data();
        auto &c = m->cpu;
        gsp_set_st(&c, 0x30); c.r[SP] = eq::sys::STCKST; c.stop = 0;
        wr_word(&c, m->symbol("SOUNDSUP"), 0);
        for (unsigned i = 0; i < audio::Channels::bytes; i += 2)
            wr_word(&c, m->symbol("chan1ram") + 8 * i, 0x6200 + i);
        if (!(m == &b ? silence_demo_sound(&c) : call(&c, m->symbol("nosounds")))) return 2;
    }
    if (!machine_comparison::same(a, b) || b.gameplay_audio.channels.read(3, audio::ChannelField::sound) != 0x6226u) {
        std::fputs("Attract sound clear differs\n", stderr);
        return 1;
    }
    if (!writes) return 2;
    std::printf("%u sound cases matched on %u calls with %u board writes\n", cases, ticks, writes);
    return 0;
}

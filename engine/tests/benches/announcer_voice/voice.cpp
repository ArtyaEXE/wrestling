#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/announcer_voice.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Event = std::array<uint32_t, 10>;
struct Bus { gsp_t *cpu; std::vector<Event> events; };
void capture(void *user, int byte)
{
    auto &bus = *static_cast<Bus *>(user);
    auto &c = *bus.cpu;
    bus.events.push_back({uint32_t(byte), c.r[SP], c.r[A0], c.r[A1], c.r[A2], c.r[A3],
                          c.r[A4], c.r[A5], c.r[A14], gsp_get_st(&c)});
}
}

int check_voice()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!b.bind_gameplay_audio(error)) return 2;
    if (!sound_bench::erase_sound_catalog(b)) return 2;
    const auto table = a.symbol("triple_sndtab"), count = (a.symbol("triple_end") - table) / 32;
    unsigned cases = 0, writes = 0, stack_checks = 0;
    auto compare = [&](bool play, uint32_t id, unsigned variant, uint32_t track) {
        Bus buses[] = {{&a.cpu, {}}, {&b.cpu, {}}};
        for (auto *m : {&a, &b}) {
            gsp_native_clear(); game_ram_bytes = m->ram.data();
            auto sym = [&](const char *k) { return m->symbol(k); };
            auto &c = m->cpu;
            gsp_set_st(&c, variant & 8 ? 0xf0000028u : 0xf0000030u);
            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x72140010u + i;
            c.r[SP] = eq::sys::STCKST; c.r[A0] = id;
            for (unsigned slot = 2; slot <= 6; ++slot) wr_long(&c, c.r[SP] - 32 * slot, 0xbe110100u + slot);
            m->hcount_seed = 5; m->user = &buses[m == &b]; m->sound_byte = capture;
            wr_word(&c, sym("SOUNDSUP"), variant & 2);
            wr_long(&c, sym("_sound_addr"), eq::sys::SOUND);
            wr_long(&c, sym("_soundirq_addr"), eq::sys::SOUNDIRQ);
            unsigned speaker = 0;
            for (const auto name : {"vincedur", "randydur", "howarddur"})
                wr_word(&c, sym(name), variant & 1 ? 0x8080u + ++speaker : 0);
            for (const auto name : {"vincechan", "randychan", "howardchan"}) wr_word(&c, sym(name), track);
            for (const auto name : {"chan1pri", "chan2pri", "chan3pri", "chan4pri"})
                wr_word(&c, sym(name), variant & 4 ? 0x7fff : 0);
            if (m == &b && !register_announcer_voice(sym, error)) return 2;
            const auto entry = sym(play ? "announcer_sound" : "WHO_IS_IT");
            if (!call(&c, entry)) return m == &b ? 1 : 2;
            if (m == &b && !gsp_native_find(entry)->calls) return 2;
            if (m == &b && play) {
                for (unsigned slot = 2; slot <= 6; ++slot) {
                    if (rd_long(&c, c.r[SP] - 32 * slot) == 0xbe110100u + slot) continue;
                    std::fprintf(stderr, "announcer wrote saved register slot %u on clip %08x\n", slot, id);
                    return 1;
                }
                ++stack_checks;
            }
        }
        if (!machine_comparison::same(a, b) || buses[0].events != buses[1].events ||
            a.sound.reply_count != b.sound.reply_count || a.sound.high != b.sound.high || a.sound.have_high != b.sound.have_high ||
            !std::equal(std::begin(a.sound.replies), std::end(a.sound.replies), std::begin(b.sound.replies))) {
            std::fprintf(stderr, "announcer play %d id %08x variant %u track %u ST %08x/%08x writes %zu/%zu\n",
                         int(play), id, variant, track, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu),
                         buses[0].events.size(), buses[1].events.size());
            return 1;
        }
        ++cases; writes += unsigned(buses[0].events.size());
        return 0;
    };
    for (uint32_t id = 0; id <= count; ++id)
        for (unsigned variant : {0u, 1u, 9u})
            if (int rc = compare(false, id, variant, 2)) return rc;
    std::vector<uint32_t> edges = {~0u, 0x80000000u, (0x80000000u - table) / 32, (0u - table) / 32};
    for (const auto name : {"announcer_start", "vince_end", "randy_end", "howards_end", "more_jerry", "triple_end"}) {
        const auto edge = (a.symbol(name) - table) / 32;
        for (auto id : {edge - 1, edge, edge + 1, edge | 0x80000000u}) edges.push_back(id);
    }
    for (auto id : edges) for (unsigned variant = 0; variant < 16; ++variant)
        for (auto track : {0u, 1u, 2u, 3u, 4u, 5u, 0xffffu})
            if (int rc = compare(true, id, variant, track)) return rc;
    std::printf("%u announcer identifications and playback calls matched with %u board writes\n", cases, writes);
    std::printf("%u announcer playbacks left all five saved register slots untouched\n", stack_checks);
    return writes && stack_checks ? 0 : 2;
}

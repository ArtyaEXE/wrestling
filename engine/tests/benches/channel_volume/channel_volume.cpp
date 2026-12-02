#include "../cmos_fixture.h"
#include "game/game.h"
#include "xlat/eq.h"
#include "machine/machine.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_channel_volume(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
using Event = std::array<uint32_t, 7>;
std::vector<Event> events;
void record_byte(void *user,int value)
{
    const auto &c=*static_cast<gsp_t *>(user);
    events.push_back({2,static_cast<uint32_t>(value),c.r[SP]});
}
} // namespace

int check_channel_volume()
{
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    m.user=&c; m.sound_byte=record_byte;
    const auto blank = c;
    const auto fade = sym("FADE_MASTER_VOL"), volume = sym("SET_LOWER_VOL");
    const auto sleep = sym("PRCSLP"), die = sym("SUCIDE"), wake = sym("DCSSOUND::NEXT_FADE.wake");
    // The pick tests end before the theme's first repeat. Compare two full repeats here,
    // including sound-port writes, sleep duration, resume address, stack depth and flags.
    std::vector<Event> theme;
    for (bool cpp : {false, true}) {
        c = blank;
        std::fill(m.ram.begin(), m.ram.end(), 0);
        gsp_native_clear();
        if (cpp && !register_channel_volume(sym, error)) return 2;
        c.r[SP] = 0x01278000;
        gsp_set_st(&c, 0xf0000030);
        wr_long(&c, sym("_sound_addr"), eq::sys::SOUND);
        wr_long(&c, sym("_soundirq_addr"), eq::sys::SOUNDIRQ);
        auto resume = sym("wmania_tune");
        events.clear();
        for (unsigned tick = 0; tick < 5; ++tick) {
            if (!gsp_run_until(&c, resume, sleep) || c.r[A0] != 8 * eq::display::TSEC) return 1;
            resume = gsp_pop(&c);
            events.push_back({3, resume, c.r[A0], c.r[A3], c.r[SP], gsp_get_st(&c)});
        }
        if (!cpp) theme = events;
        else if (events != theme || !gsp_native_find(sym("wmania_tune"))->calls) {
            std::fprintf(stderr, "selection theme diverged from original audio or sleep state\n");
            return 1;
        }
    }
    unsigned count = 0;
    for (auto entry : {fade, volume})
        for (auto level : {0u, 1u, 28u, 127u, 254u, 255u, 256u, ~0u, 0x80000000u})
            for (unsigned length : {0u, 1u, 2u, 7u})
                for (unsigned channel : {0u, 1u, 3u, 0xffffu}) {
                    std::vector<Event> wanted;
                    for (bool cpp : {false, true}) {
                        gsp_native_clear();
                        if (cpp && !register_channel_volume(sym, error)) return 2;
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0);
                        c.r[SP] = 0x01278000;
                        gsp_set_st(&c, 0xf0000030);
                        wr_long(&c,sym("_sound_addr"),eq::sys::SOUND);
                        wr_long(&c,sym("_soundirq_addr"),eq::sys::SOUNDIRQ);
                        gsp_push(&c, kGspBack);
                        c.r[A8] = length;
                        c.r[A11] = c.r[A1] = channel;
                        c.r[A0] = level;
                        cabinet_fixture::adjustment(&c, eq::audit::ADJVOLUME, level);
                        events.clear();
                        c.pc = entry;
                        unsigned ticks = 0;
                        while (c.pc != die && c.pc != kGspBack && !c.stop) {
                            if (c.pc == sleep) {
                                const auto next = gsp_pop(&c);
                                events.push_back({3, next, c.r[A0], c.r[A8], c.r[A9], c.r[A10], c.r[SP]});
                                if (next != wake || c.r[A0] != 1 || ++ticks > (length ? length : 4)) return 1;
                                // The original zero-duration fade wraps. Compare the first four ticks.
                                if (!length && ticks == 4) break;
                                c.pc = next;
                            } else {
                                auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                    [&](const auto &x) { return x.start <= c.pc && c.pc < x.end; });
                                if (mod == gsp_modules + gsp_nmodules) return 2;
                                c.budget = 1;
                                mod->fn(&c);
                            }
                        }
                        events.push_back({4, c.pc, c.r[A0], c.r[A8], c.r[A9], c.r[A10], c.r[SP]});
                        if (c.stop || (entry == volume && c.pc != kGspBack) ||
                            (entry == fade && length && (ticks != length || c.pc != die))) return 1;
                        if (!cpp) wanted = events;
                        else if (!gsp_native_find(entry)->calls || events != wanted) {
                            std::fprintf(stderr, "channel volume level=%u duration=%u channel=%u ticks=%u\n",
                                         level, length, channel, ticks);
                            return 1;
                        }
                    }
                    ++count;
                }
    std::printf("%u channel commands and fades match at every sound, sleep and exit\n", count);
    return 0;
}

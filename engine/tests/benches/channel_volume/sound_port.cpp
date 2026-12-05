#include "../machine_compare.h"
#include "audio/event.h"
#include "audio/player.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Write=std::array<uint32_t,8>;
struct Bus {
    machine::Machine *machine;
    bool redirect;
    std::vector<Write> writes;
};
void capture(void *user,int byte)
{
    auto &bus=*static_cast<Bus *>(user);
    auto &m=*bus.machine; auto &c=m.cpu;
    bus.writes.push_back({uint32_t(byte),c.r[SP],gsp_get_st(&c),c.r[A0],c.r[A1],c.r[A2],c.r[A3],c.r[A4]});
    if (bus.redirect && bus.writes.size()==1) wr_long(&c,m.symbol("_sound_addr"),m.symbol("ram_lst"));
}

int check_command_events(machine::Machine &reference, machine::Machine &candidate)
{
    using audio::SoundEvent;
    enum Setup { ready, partial, booting, reset_held, short_field, remapped_status, remapped_output, muted };
    unsigned direct = 0, legacy = 0;
    std::string error;
    for (unsigned map = 0; map < 5; ++map) {
        for (const auto setup : {ready, partial, booting, reset_held, short_field, remapped_status, remapped_output, muted}) {
            for (const uint32_t command : {0u, 999u, 0x55aau, 0x10010u, 0x80000000u}) {
                std::vector<SoundEvent> events[2];
                std::vector<int> bytes[2];
                for (auto *m : {&reference, &candidate}) {
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto &c = m->cpu;
                    auto sym = [&](const char *name) { return m->symbol(name); };
                    if (!m->set_io_map(map)) return 2;
                    gsp_set_st(&c, setup == short_field ? 0xf0000028u : 0xf0000030u);
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x43ce0000u + i;
                    c.r[SP] = eq::sys::STCKST;
                    c.r[A3] = command;
                    m->sound.have_high = setup == partial;
                    m->sound.boot_pending = setup == booting;
                    m->sound.reset_held = setup == reset_held;
                    m->sound.high = 0x55;
                    m->sound.reply_count = 0;
                    std::fill(std::begin(m->sound.replies), std::end(m->sound.replies), 0);
                    m->user = &events[m == &candidate];
                    m->sound_byte = [](void *user, int byte) {
                        static_cast<std::vector<SoundEvent> *>(user)->push_back({SoundEvent::port_byte, byte});
                    };
                    m->sound_event = [](void *user, SoundEvent event) {
                        static_cast<std::vector<SoundEvent> *>(user)->push_back(event);
                    };
                    const auto scratch = sym("ram_lst");
                    wr_word(&c, scratch, 0x800);
                    wr_word(&c, sym("SOUNDSUP"), setup == muted);
                    if (setup == remapped_status) wr_long(&c, sym("_soundirq_addr"), scratch);
                    if (setup == remapped_output) wr_long(&c, sym("_sound_addr"), scratch);
                    if (m == &candidate && !register_sound_port(sym, error)) return 2;
                    if (!call(&c, sym("SNDSND"))) return 2;
                    for (auto event : events[m == &candidate]) event.write_port_bytes([&](int byte) {
                        bytes[m == &candidate].push_back(byte);
                    });
                }
                const auto words = std::count_if(events[1].begin(), events[1].end(), [](SoundEvent event) {
                    return event.kind == SoundEvent::command_word;
                });
                if (setup == ready && command == 999 &&
                    (candidate.sound.reply_count != 1 || candidate.sound.replies[0] != 0x0013)) {
                    std::fputs("Direct sound revision reply differs\n", stderr);
                    return 1;
                }
                const bool use_word = (setup == ready || setup == partial) && command < 0x80000000u;
                if (words != (use_word ? 1 : 0) || bytes[0] != bytes[1] ||
                    !machine_comparison::same(reference, candidate) || reference.sound.reply_count != candidate.sound.reply_count ||
                    reference.sound.have_high != candidate.sound.have_high || reference.sound.high != candidate.sound.high ||
                    reference.sound.boot_pending != candidate.sound.boot_pending ||
                    !std::equal(std::begin(reference.sound.replies), std::end(reference.sound.replies), std::begin(candidate.sound.replies))) {
                    std::fprintf(stderr, "sound event map %u setup %u command %08x direct %td\n",
                                 map, unsigned(setup), command, words);
                    return 1;
                }
                if (words) ++direct;
                else ++legacy;
            }
        }
    }
    std::printf("%u direct sound commands and %u legacy port cases matched all five address maps\n", direct, legacy);
    return 0;
}

int check_mixer_events()
{
    using audio::Player;
    using audio::SoundEvent;
    constexpr auto byte = SoundEvent::port_byte, word = SoundEvent::command_word;
    Player reference, candidate;
    auto apply = [&](std::initializer_list<SoundEvent> events) {
        for (auto event : events) {
            event.write_port_bytes([&](int value) { reference.byte(value); });
            candidate.event(event);
        }
    };
    auto same = [&](uint64_t commands, uint64_t volume_words, uint64_t stops) {
        const auto &original = reference.stats(), &actual = candidate.stats();
        const bool matched = actual.commands == commands && actual.volumes == volume_words && actual.stops == stops &&
            actual.commands == original.commands && actual.volumes == original.volumes && actual.stops == original.stops &&
            actual.started == original.started && actual.unknown == original.unknown;
        if (!matched) std::fprintf(stderr, "mixer command events diverged after %llu expected commands\n",
                                   static_cast<unsigned long long>(commands));
        return matched;
    };
    apply({{word, 0x55aa}, {word, 0x20df}, {word, 0}});
    if (!same(3, 1, 1)) return 1;
    // Drop a word while reset is held, then use its first byte to skip the power-on test.
    apply({{byte, -1}, {word, 0}, {byte, -2}, {word, 0x1255}, {byte, 0xaa}, {word, 0x10ef}});
    if (!same(5, 2, 1)) return 1;
    // Complete a queued high byte and carry the next byte into the volume payload.
    apply({{byte, 0x55}, {word, 0xab34}, {byte, 0xcb}});
    if (!same(7, 3, 1)) return 1;
    apply({{byte, -1}, {byte, -2}});
    std::vector<int16_t> samples(2 * 13000);
    reference.render(samples.data(), 13000);
    candidate.render(samples.data(), 13000);
    apply({{word, 0x55af}, {word, 0x7f80}, {word, 0}, {word, 0x4321}});
    if (!same(11, 4, 2) || candidate.stats().unknown.count(0x4321) != 1) return 1;
    std::puts("Mixer accepted the same command, volume and stop sequence across resets and partial words");
    return 0;
}
}

int check_sound_port()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases=0, bytes=0, timeouts=0;
    for (auto command : {0u,1u,0x80u,0x1255u,0xffaau,0x10010u,0x7fffffffu,0x80000000u,~0u})
        for (unsigned board=0; board<4; ++board) for (unsigned flags=0; flags<8; ++flags) {
            Bus buses[]={{&a,bool(flags&4),{}},{&b,bool(flags&4),{}}};
            for (auto &bus : buses) {
                auto &m=*bus.machine; auto &c=m.cpu; auto sym=[&](const char *s){return m.symbol(s);};
                gsp_native_clear(); game_ram_bytes=m.ram.data();
                gsp_set_st(&c,(flags&1 ? 0xf0000030u : 0x28u));
                for (unsigned i=0; i<32; ++i) c.r[i]=0x2a70f03cu+i;
                c.r[A3]=command; c.r[SP]=eq::sys::STCKST;
                constexpr uint32_t stack_seed = 0xa5538200u;
                for (unsigned i = 0; i < 5; ++i)
                    wr_long(&c, eq::sys::STCKST - (i + 2) * 32, stack_seed + i);
                const unsigned seed=7+board;
                m.hcount_seed=seed;
                m.user=&bus; m.sound_byte=capture;
                wr_word(&c,sym("SOUNDSUP"),flags&2 ? ~0u : 0);
                wr_long(&c,sym("_sound_addr"),eq::sys::SOUND);
                // The high byte of HCOUNT never sets its sign bit. Every read advances its seed,
                // so this fixture also counts every read in both 130-iteration timeouts.
                const auto status=board==0 ? eq::sys::SOUNDIRQ : board==1 ? eq::gsp::HCOUNT-4 :
                                  board==2 ? eq::gsp::HCOUNT+4 : sym("ram_lst")+32;
                wr_long(&c,sym("_soundirq_addr"),status);
                wr_word(&c,sym("ram_lst"),0xba55);
                wr_long(&c,sym("ram_lst")+32,0xffff);
                if (&m==&b && !register_sound_port(sym,error)) return 2;
                const auto entry=sym("SNDSND");
                if (!call(&c,entry) || (&m==&b && !gsp_native_find(entry)->calls)) return 2;
                for (unsigned i = 0; i < 5; ++i) {
                    const auto expected = &m == &a ? c.r[A0 + i] : stack_seed + i;
                    if (rd_long(&c, eq::sys::STCKST - (i + 2) * 32) != expected) return 1;
                }
                if (&m==&a) {
                    const bool sends=!(flags&2) && command<0x80000000u;
                    if (bus.writes.size()!=(sends ? bus.redirect ? 1u : 2u : 0u)) return 2;
                    if (board==2 && sends) {
                        auto after=seed;
                        for (unsigned i=0; i<260; ++i) after=after*1103515245u+12345u;
                        if (after!=m.hcount_seed) return 2;
                        timeouts+=2;
                    }
                }
            }
            if (!machine_comparison::same(a,b) || buses[0].writes!=buses[1].writes || a.sound.reply_count!=b.sound.reply_count ||
                a.sound.have_high!=b.sound.have_high || a.sound.high!=b.sound.high ||
                !std::equal(std::begin(a.sound.replies),std::end(a.sound.replies),std::begin(b.sound.replies))) {
                std::fprintf(stderr,"sound port command %08x board %u flags %u bytes %zu/%zu\n",command,board,flags,
                             buses[0].writes.size(),buses[1].writes.size()); return 1;
            }
            ++cases; bytes+=unsigned(buses[0].writes.size());
        }
    std::printf("%u sound port calls matched across %u writes and %u readiness timeouts\n",cases,bytes,timeouts);
    if (const int result = check_command_events(a, b)) return result;
    return check_mixer_events();
}

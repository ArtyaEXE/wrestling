#include "../machine_compare.h"
#include "../match_sound_tables.h"
#include "game/announcer_queue.h"
#include "game/sound_effects.h"

int check_voices()
{
    using namespace wwf;
    using namespace game;
    machine::Machine reference, native;
    std::string error;
    if (!reference.init("../../xlat", error) || !native.init("../../xlat", error)) return 2;
    if (!native.bind_gameplay_audio(error)) return 2;
    if (!sound_bench::compare_match_sound_tables(reference)) return 1;
    if (!sound_bench::erase_match_sound_tables(native)) return 2;
    const auto table = native.symbol("WHICH_CHANNEL");
    if (!sound_bench::erase_sound_catalog(native) || !sound_bench::erase_sound_table(native, table, table + 4 * 128))
        return 2;
    unsigned cases = 0, writes = 0;
    for (const auto entry : {"DO_CHOKE", "DO_OTHERNONO", "DO_NONO", "MAKE_HIM_SCREAM", "DO_SCREAM", "DO_WAIL",
                             "DO_BRET_PUSH", "DO_DOINK_PUSH", "DO_SHAWN_PUSH", "DO_RAZOR_PUSH", "DO_LEX_PUSH",
                             "VINCE_START_ROUND2_3"}) {
        for (unsigned fighter = 0; fighter < 9; ++fighter) for (unsigned channel : {0u, 3u}) {
            sound_bench::Output output[2];
            for (auto *m : {&reference, &native}) {
                if (!m->load_state("ladder.state")) return 2;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *name) { return m->symbol(name); };
                auto &c = m->cpu;
                gsp_set_st(&c, 0x30);
                c.r[SP] = eq::sys::STCKST;
                c.r[A13] = sym("SPRCSTR");
                const auto target = c.r[A13] + eq::mproc::SPRCSIZ;
                wr_word(&c, c.r[A13] + eq::plyr::WRESTLERNUM, fighter);
                wr_word(&c, target + eq::plyr::WRESTLERNUM, (fighter + 1) % 9);
                wr_long(&c, c.r[A13] + eq::plyr::ATTACH_PROC, target);
                wr_long(&c, c.r[A13] + eq::plyr::WHOIHIT, target);
                sound_bench::prepare(*m);
                wr_long(&c, sym("RAND"), (fighter + 1) * 0x23456789u);
                wr_long(&c, sym("chan3scp"), 0x9bcd4321u);
                wr_word(&c, sym("ENDLESS_SOUND"), channel);
                output[m == &native].attach(*m);
                if (m == &native && (!register_sound_effects(sym, error) || !register_announcer_queue(sym, error))) return 2;
                if (!call(&c, sym(entry))) return m == &native ? 1 : 2;
                if (m == &native) {
                    const auto handler = gsp_native_find(sym(entry));
                    if (!handler || !handler->calls) return 2;
                }
            }
            if (output[0].writes != output[1].writes || !machine_comparison::same(reference, native)) {
                std::fprintf(stderr, "%s wrestler %u previous channel %u\n", entry, fighter, channel);
                return 1;
            }
            writes += static_cast<unsigned>(output[0].writes.size());
            ++cases;
        }
    }
    std::printf("%u wrestler voice cases matched, including %u sound-board writes\n", cases, writes);
    if (!writes) return 2;
    for (auto seed : {0u, 1u, 0x55555555u, 0xffffffffu}) for (bool muted : {false, true}) {
        sound_bench::Output output[2];
        for (auto *m : {&reference, &native}) {
            if (!m->load_state("ladder.state")) return 2;
            gsp_native_clear();
            game_ram_bytes = m->ram.data();
            auto sym = [&](const char *name) { return m->symbol(name); };
            auto &c = m->cpu;
            gsp_set_st(&c, 0x30);
            c.r[SP] = eq::sys::STCKST;
            c.r[A9] = 0xd3;
            c.r[A11] = 2;
            sound_bench::prepare(*m);
            wr_word(&c, sym("SOUNDSUP"), muted);
            wr_long(&c, sym("RAND"), seed);
            output[m == &native].attach(*m);
            if (m == &native && !register_announcer_queue(sym, error)) return 2;
            const auto wake = sym("DCSSOUND::NO_NEED_TO_DO_NEXT_ONE.wake"), sleep = sym("PRCSLP");
            if (!wake || !sleep || !gsp_run_until(&c, wake, sleep)) return 2;
            if (rd_long(&c, c.r[SP]) != wake || c.r[A11] != 1 ||
                output[m == &native].writes.size() != (muted ? 0u : 2u)) return 1;
        }
        if (output[0].writes != output[1].writes || !machine_comparison::same(reference, native)) {
            std::fprintf(stderr, "pin prompt seed %08x muted %d wait %u/%u status %08x/%08x\n", seed, muted,
                         reference.cpu.r[A0], native.cpu.r[A0], gsp_get_st(&reference.cpu), gsp_get_st(&native.cpu));
            return 1;
        }
    }
    std::puts("Eight pin prompt wakes matched the next wait with both live and muted audio");
    return 0;
}

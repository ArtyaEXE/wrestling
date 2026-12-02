#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/announcer_queue.h"
#include "game/sound_effects.h"

int check_voices()
{
    using namespace wwf;
    using namespace game;
    machine::Machine reference, native;
    std::string error;
    if (!reference.init("../../xlat", error) || !native.init("../../xlat", error)) return 2;
    unsigned cases = 0, writes = 0;
    for (const auto entry : {"DO_CHOKE", "DO_OTHERNONO", "DO_NONO", "MAKE_HIM_SCREAM", "DO_SCREAM"}) {
        for (unsigned fighter = 0; fighter < 9; ++fighter) for (unsigned channel : {0u, 3u}) {
            sound_bench::Output output[2];
            for (auto *m : {&reference, &native}) {
                if (!m->load_state("ladder.state")) return 2;
                gsp_native_clear();
                gsp_ram = m->ram.data();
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
    return writes ? 0 : 2;
}

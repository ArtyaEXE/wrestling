#include "../machine_compare.h"
#include "../match_sound_tables.h"
#include "game/announcer_queue.h"
#include "xlat/eq.h"

namespace {
int check_speech_tables()
{
    using namespace wwf;
    using namespace game;
    using namespace sound_data;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error) || !port.bind_gameplay_audio(error) ||
        !sound_bench::erase_match_sound_tables(port)) return 2;

    unsigned cases = 0, queued = 0, repeat_cases = 0;
    for (const auto &layout : kSpeechLayouts) {
        if (layout.phrases == ClipTable::special_last_stuff) continue;
        const auto &clips = clip_table(layout.phrases);
        for (unsigned seed = 0; seed < 8; ++seed) for (bool recent : {false, true}) for (bool repeat : {false, true}) {
            sound_bench::Output output[2];
            for (auto *m : {&original, &port}) {
                if (!m->load_state("ladder.state")) return 2;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                auto sym = [&](const char *name) { return m->symbol(name); };
                gsp_set_st(&c, 0x30);
                c.r[SP] = eq::sys::STCKST;
                c.r[A13] = sym("PRCSTR");
                c.r[A0] = 1000;
                c.r[A2] = sym(clips.symbol);
                c.r[A5] = seed;
                sound_bench::prepare(*m);
                for (unsigned index = 0; index < 4; ++index)
                    wr_word(&c, sym("LAST_VOICE") + index * 16, recent ? clips.words[0] : 0x7777);
                wr_long(&c, sym("WHICH_LAST_VOICE"), sym("LAST_VOICE") + (seed % 4) * 16);
                wr_word(&c, sym("REPEAT_STATE"), repeat ? 2 : 0);
                wr_word(&c, sym("repeat_mode_exists"), 0);
                wr_word(&c, sym("crowd_dummy_exists"), seed & 1);
                const auto queue = sym("ANNOUNCE_QUEUE");
                wr_long(&c, sym("CURRENT_ANN_QUEUE"), queue);
                wr_long(&c, sym("NEXT_ANN_QUEUE"), queue);
                wr_long(&c, sym("RAND"), (seed + 1) * 0x23456789u);
                m->hcount_seed = seed * 0x41c64e6du;
                output[m == &port].attach(*m);
                if (m == &port && !register_announcer_queue(sym, error)) return 2;
                if (!call(&c, sym("ADD_TO_QUEUE"))) return m == &port ? 1 : 2;
                if (m == &original && rd_long(&c, sym("NEXT_ANN_QUEUE")) != queue) ++queued;
            }
            const auto same_state = machine_comparison::same(original, port);
            if (output[0].writes != output[1].writes || !same_state) {
                std::fprintf(stderr, "speech table %s seed %u recent %d repeat %d ST %08x/%08x noise %08x/%08x writes %zu/%zu\n",
                             clips.symbol, seed, recent, repeat, gsp_get_st(&original.cpu), gsp_get_st(&port.cpu),
                             original.hcount_seed, port.hcount_seed, output[0].writes.size(), output[1].writes.size());
                return 1;
            }
            ++cases;
            repeat_cases += repeat;
        }
    }
    std::printf("%u speech table requests matched with ROM erased, including %u repeat cases and %u queued phrases\n",
                cases, repeat_cases, queued);
    return queued ? 0 : 2;
}
}

int check_rope_comments()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error) || !port.bind_gameplay_audio(error)) return 2;
    if (!sound_bench::erase_match_sound_tables(port)) return 2;
    const SymbolLookup lookup = [&](const char *name) { return port.symbol(name); };
    bind_rope_commentary({lookup, error});
    if (!error.empty()) return 2;

    unsigned queued[2]{};
    for (auto action : {RopeComment::climb, RopeComment::jump}) {
        const bool climb = action == RopeComment::climb;
        // First MOVE through RETS of Doink's original climb and jump commentary blocks.
        const auto entry = climb ? original.symbol("__blk368#no_climb") - 0xe0
                                 : original.symbol("__blk577#action_table") - 0xb0;
        for (unsigned seed = 0; seed < 8; ++seed) for (bool busy : {false, true}) {
            std::vector<int> sounds[2];
            for (auto *m : {&original, &port}) {
                if (!m->load_state("ladder.state")) return 2;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                const auto sym = [&](const char *name) { return m->symbol(name); };
                const auto wrestler = sym("PRCSTR"), first = sym("ANNOUNCE_QUEUE");
                gsp_set_st(&c, 0x30);
                c.r[SP] = eq::sys::STCKST;
                c.r[A13] = wrestler;
                wr_word(&c, wrestler + eq::plyr::WRESTLERNUM, 6);
                wr_word(&c, wrestler + eq::plyr::PLYRNUM, 1);
                wr_word(&c, sym("REPEAT_STATE"), 0);
                wr_long(&c, sym("WHICH_LAST_VOICE"), sym("LAST_VOICE"));
                wr_long(&c, sym("CURRENT_ANN_QUEUE"), first);
                wr_long(&c, sym("NEXT_ANN_QUEUE"), first + (busy ? 16 : 0));
                for (const char *name : {"vincedur", "randydur", "howarddur"}) wr_word(&c, sym(name), 0);
                wr_long(&c, sym("RAND"), (seed + 1) * 0x23456789u);
                m->hcount_seed = seed * 0x41c64e6du;
                m->user = &sounds[m == &port];
                m->sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };
                if (m == &original) {
                    if (!call(&c, entry)) return 2;
                } else {
                    const auto calls = c.sync_calls;
                    Frame frame(&c);
                    if (!request_rope_comment(&c, wrestler, action) || c.sync_calls != calls) return 1;
                }
                const auto next = rd_long(&c, sym("NEXT_ANN_QUEUE"));
                if (busy && next != first + 16) return 1;
                if (!busy && next != first && m == &original) ++queued[climb ? 0 : 1];
            }
            if (sounds[0] != sounds[1] || !machine_comparison::same(original, port)) {
                std::fprintf(stderr, "rope %s seed %u busy %d ST %08x/%08x\n", climb ? "climb" : "jump", seed, busy,
                             gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
                return 1;
            }
        }
    }
    std::printf("32 rope commentary requests matched, %u climb and %u jump requests queued\n", queued[0], queued[1]);
    return queued[0] && queued[1] ? check_speech_tables() : 2;
}

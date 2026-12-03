#include "../machine_compare.h"
#include "game/announcer_queue.h"
#include "xlat/eq.h"

int check_rope_comments()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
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
                gsp_ram = m->ram.data();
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
    return queued[0] && queued[1] ? 0 : 2;
}

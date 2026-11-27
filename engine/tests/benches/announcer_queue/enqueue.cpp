#include "../machine_compare.h"
#include "game/announcer_queue.h"
#include "xlat/eq.h"

int check_enqueue()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto first = a.symbol("ANNOUNCE_QUEUE"), end = a.symbol("EOF_ANNOUNCE_QUEUE");
    const auto table = a.symbol("triple_sndtab"), limit = (a.symbol("triple_end") - table) / 32;
    const unsigned clips[] = {0, 0xdf, 0xe0, (a.symbol("vince_end") - table) / 32,
                              (a.symbol("randy_end") - table) / 32, (a.symbol("howards_end") - table) / 32,
                              (a.symbol("more_jerry") - table) / 32, limit, limit + 1, ~0u, 0x80000000u};
    unsigned cases = 0, rope_adds = 0, rope_skips = 0;
    auto compare = [&](const char *name, unsigned clip, unsigned flags, unsigned seed, bool rope) {
        const auto fs = flags & 8 ? 8u : 16u;
        const auto pos = flags & 1 ? end - fs : first;
        for (auto *m : {&a, &b}) {
            auto sym = [&](const char *n){return m->symbol(n);};
            gsp_native_clear();
            gsp_ram = m->ram.data();
            auto &c = m->cpu;
            gsp_set_st(&c, 0xf0000020 | fs);
            for (int i = 0; i < 32; ++i) c.r[i] = 0xab345000 + i;
            c.r[A0] = clip;
            c.r[SP] = eq::sys::STCKST;
            wr_long(&c, sym("NEXT_ANN_QUEUE"), pos);
            wr_long(&c, sym("CURRENT_ANN_QUEUE"), flags & 2 ? pos - 16 : pos);
            for (auto dur : {"vincedur", "randydur", "howarddur"}) wr_word(&c, sym(dur), flags & 4);
            m->hcount_seed = seed * 0x41c64e6du;
            wr_long(&c, sym("RAND"), (seed + 1) * 0x23456789u);
            if (m == &b && !register_announcer_queue(sym, error)) return 2;
            const auto entry = sym(name);
            if (!call(&c, entry)) return m == &a ? 2 : 1;
            if (m == &b && !gsp_native_find(entry)->calls) return 2;
            if (m == &a && rope) {
                if (rd_long(&c, sym("NEXT_ANN_QUEUE")) != pos) ++rope_adds;
                else ++rope_skips;
            }
        }
        if (!machine_comparison::same(a,b)) {
            std::fprintf(stderr, "%s clip %x flags %x seed %u ST %08x/%08x\n", name, clip, flags, seed,
                         gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
            return 1;
        }
        ++cases;
        return 0;
    };
    for (auto name : {"ADD_VOICE", "IF_SILENT_ADD_VOICE"}) for (unsigned flags = 0; flags < 16; ++flags)
        for (auto clip : clips)
            if (int result = compare(name, clip, flags, 1, false)) return result;
    for (unsigned seed = 0; seed < 80; ++seed) for (unsigned flags = 0; flags < 8; ++flags)
        if (int result = compare("MAYBE_BOUNCE_ROPE", 0, flags, seed, true)) return result;
    std::printf("%u voice queue requests matched, %u rope announcements queued, %u skipped\n", cases, rope_adds, rope_skips);
    return rope_adds && rope_skips ? 0 : 2;
}

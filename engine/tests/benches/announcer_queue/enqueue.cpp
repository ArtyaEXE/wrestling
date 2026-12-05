#include "../machine_compare.h"
#include "game/announcer_queue.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;

int check_direct_queue(machine::Machine &reference, machine::Machine &candidate)
{
    const auto first = reference.symbol("ANNOUNCE_QUEUE");
    const auto next = reference.symbol("NEXT_ANN_QUEUE"), current = reference.symbol("CURRENT_ANN_QUEUE");
    const auto entry = reference.symbol("ADD_VOICE");
    const auto limit = (reference.symbol("triple_end") - reference.symbol("triple_sndtab")) / 32;
    const auto base = candidate.cpu.audio_ram_base;
    auto raw = candidate.ram.begin() + (base - machine::kRamBase) / 8;
    std::fill_n(raw, audio::GameplayAudio::bytes, uint8_t{0x9b});
    unsigned cases = 0;
    for (unsigned slot : {0u, 17u, 39u}) {
        for (auto *m : {&reference, &candidate}) {
            game_ram_bytes = m->ram.data();
            wr_long(&m->cpu, next, first + slot * 16);
            wr_long(&m->cpu, current, first + slot * 16);
        }
        for (unsigned i = 0; i < audio::Commentary::clip_count + 6; ++i) {
            const auto clip = i % 6 == 0 ? ~0u : (i % 6 == 1 ? limit + 1 : i * 13);
            auto &old = reference.cpu;
            game_ram_bytes = reference.ram.data();
            gsp_native_clear();
            gsp_set_st(&old, 0x30); old.r[SP] = eq::sys::STCKST; old.r[A0] = clip;
            if (!call(&old, entry)) return 2;
            const auto expected_tail = rd_long(&old, next);
            game_ram_bytes = candidate.ram.data();
            auto &cpp = candidate.cpu;
            gsp_set_st(&cpp, 0x30); cpp.r[SP] = eq::sys::STCKST;
            cpp.running_slice = GSP_DIRECT_TASK;
            if (!enqueue_voice_clip(&cpp, clip) || voice_queue_positions(&cpp).tail != expected_tail ||
                !machine_comparison::same(reference, candidate, 256, ~0u, 0)) {
                std::fprintf(stderr, "Direct voice enqueue differs at starting slot %u step %u\n", slot, i);
                return 1;
            }
            ++cases;
        }
    }
    if (!std::all_of(raw, raw + audio::GameplayAudio::bytes, [](uint8_t byte) { return byte == 0x9b; })) {
        std::fputs("Direct voice enqueue wrote historical RAM\n", stderr);
        return 1;
    }
    std::printf("%u direct requests matched through queue wrap and rejected clips with separate C++ state\n", cases);
    return 0;
}
}

int check_enqueue()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) || !b.bind_gameplay_audio(error)) return 2;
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
            game_ram_bytes = m->ram.data();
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
    return rope_adds && rope_skips ? check_direct_queue(a, b) : 2;
}

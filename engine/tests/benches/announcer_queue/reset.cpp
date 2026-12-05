#include "../machine_compare.h"
#include "game/announcer_queue.h"
#include "xlat/eq.h"

int check_reset()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    const SymbolLookup lookup = [&](const char *name) { return port.symbol(name); };
    bind_voice_queue({lookup, error});
    if (!error.empty()) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
    gsp_native_clear();
    for (unsigned width : {32u, 24u, 16u, 8u}) {
        for (auto *m : {&original, &port}) {
            std::fill(m->ram.begin(), m->ram.end(), 0xa5);
            if (m == &port) {
                if (!m->bind_gameplay_audio(error)) return 2;
                const auto start = (m->cpu.audio_ram_base - machine::kRamBase) / 8;
                m->gameplay_audio.restore(m->cpu.audio_ram_base, m->ram.data() + start);
            }
            game_ram_bytes = m->ram.data();
            auto *c = &m->cpu;
            c->r[SP] = eq::sys::STCKST;
            gsp_set_st(c, 0xf0000030u);
            c->fs[1] = static_cast<uint8_t>(width);
            wr_long(c, m->symbol("CURRENT_ANN_QUEUE"), m->symbol("EOF_ANNOUNCE_QUEUE") - 16);
            wr_long(c, m->symbol("NEXT_ANN_QUEUE"), m->symbol("ANNOUNCE_QUEUE") + 16);
            if (m == &original) {
                if (!call(c, m->symbol("RESET_VOICE_QUEUE")) || !call(c, m->symbol("CLEAR_SPEECH_REPEAT"))) return 2;
            } else {
                reset_voice_queue(c);
                clear_speech_history(c);
            }
        }
        if (!machine_comparison::same(original, port, 4)) {
            std::fprintf(stderr, "Voice queue and history reset differ at width %u\n", width);
            return 1;
        }
    }
    std::puts("Queue and history reset matched in RAM, registers and flags at four field widths");
    return 0;
}

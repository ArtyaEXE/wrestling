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
    for (auto *m : {&original, &port}) {
        std::fill(m->ram.begin(), m->ram.end(), 0xa5);
        gsp_ram = m->ram.data();
        auto *c = &m->cpu;
        c->r[SP] = eq::sys::STCKST;
        gsp_set_st(c, 0xf0000030u);
        wr_long(c, m->symbol("CURRENT_ANN_QUEUE"), m->symbol("EOF_ANNOUNCE_QUEUE") - 16);
        wr_long(c, m->symbol("NEXT_ANN_QUEUE"), m->symbol("ANNOUNCE_QUEUE") + 16);
        if (m == &original) {
            if (!call(c, m->symbol("RESET_VOICE_QUEUE"))) return 2;
        } else {
            reset_voice_queue(c);
        }
    }
    if (!machine_comparison::same(original, port, 4)) return 1; // reference return address
    std::puts("wrapped nonempty voice queue reset matched in RAM, registers and flags");
    return 0;
}

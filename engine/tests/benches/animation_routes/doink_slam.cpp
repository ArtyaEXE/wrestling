#include "../sound_writes.h"
#include <cstdio>

int check_doink_slam()
{
    using namespace wwf;
    using namespace game;
    for (unsigned repeat : {0u, 1u, 2u, 3u, 4u, 5u}) {
        sound_bench::Output outputs[2];
        for (bool cpp : {false, true}) {
            machine::Machine machine;
            std::string error;
            if (!machine.init("../../xlat", error)) return 2;
            auto sym = [&](const char *name) { return machine.symbol(name); };
            gsp_native_clear();
            if (cpp && !native::register_all(sym, error)) return 2;
            const auto callback = sym("DO_DOINK_SLAM"), start = sym("_next_command1");
            if (!callback || !start) return 2;
            auto &c = machine.cpu;
            unsigned visits = 0;
            gsp_block_profile profile{nullptr, callback, &visits,
                [](void *n, uint32_t) { ++*static_cast<unsigned *>(n); }, nullptr};
            c.block_profile = &profile;
            sound_bench::prepare(machine);
            outputs[cpp].attach(machine);
            gsp_set_st(&c, 0x30);
            c.r[SP] = eq::sys::STCKST;
            c.r[A13] = sym("SPRCSTR");
            c.r[A10] = c.r[A13] + eq::plyr::ANIMODE;
            wr_word(&c, c.r[A13] + eq::plyr::RPT_COUNT, repeat);
            // Isolate the ANI_CODE operand used by the Doink scripts and end at the next opcode.
            const auto script = sym("ram_lst");
            c.r[A4] = script;
            wr_word(&c, script, 0x801e);
            wr_long(&c, script + 16, callback);
            wr_word(&c, script + 48, 0x8049);
            if (!call(&c, start)) return 1;
            const auto *handler = gsp_native_find(start);
            const auto *voice = gsp_native_find(callback);
            if (cpp && (!handler || !handler->calls || !voice || !voice->calls || visits)) return 1;
            if (!cpp && visits != 1) return 1;
            std::printf("Doink repeat %u, native %u, translated callback entries %u, sound writes %zu\n",
                        repeat, unsigned(cpp), visits, outputs[cpp].writes.size());
        }
        if (outputs[0].writes != outputs[1].writes) return 1;
        if ((repeat == 0 && outputs[0].writes.empty()) || (repeat == 5 && !outputs[0].writes.empty())) return 1;
    }
    return 0;
}

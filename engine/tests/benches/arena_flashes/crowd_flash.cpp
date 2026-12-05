#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>

int check_crowd_flash()
{
    using namespace wwf;
    using namespace wwf::game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    if (!native::register_all(sym, error)) return 2;
    const int registered = wwf::game::native_count();
    for (unsigned reduce : {0u, 1u, 0xffffu}) {
        for (unsigned state : {3u, eq::game::INPREGAME2, 9u}) {
            std::vector<uint8_t> expected;
            std::array<uint32_t, 4> regs{};
            for (bool cpp : {false, true}) {
                if (!m.load_state("ladder.state")) return 2;
                auto &c = m.cpu;
                c.st_rest &= ~GSP_ST_IE;
                c.r[A13] = rd_long(&c, sym("process_ptrs"));
                c.r[A0] = rd_long(&c, sym("OBJLST"));
                wr_word(&c, sym("reduce_bog"), reduce);
                wr_word(&c, sym("GAMSTATE"), state);
                const auto sp = c.r[SP];
                wwf::game::set_native_count(cpp ? registered : 0);
                if (!gsp_call(&c, sym("DO_FLASH")) || c.r[SP] != sp) return 1;
                auto state_ram = m.ram;
                const auto end = (sp - machine::kRamBase) / 8;
                std::fill(state_ram.begin() + end - 1024, state_ram.begin() + end, 0);
                std::array<uint32_t, 4> saved{c.r[A0], c.r[A1], c.r[A7], c.r[A8]};
                if (cpp && (state_ram != expected || saved != regs)) return 1;
                expected = std::move(state_ram);
                regs = saved;
            }
        }
    }
    std::puts("9 crowd flash watcher cases matched process creation, RAM and caller registers");
    return 0;
}

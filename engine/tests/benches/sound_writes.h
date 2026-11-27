#pragma once
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace sound_bench {
using Write = std::array<uint32_t, 3>;

// Record actual board traffic, including the stack depth and the scratch register visible at each byte.
struct Output {
    std::vector<Write> writes;
    gsp_t *cpu = nullptr;
    void attach(wwf::machine::Machine &m)
    {
        cpu = &m.cpu;
        m.user = this;
        m.sound_byte = [](void *user, int byte) {
            auto &o = *static_cast<Output *>(user);
            o.writes.push_back({uint32_t(byte), o.cpu->r[wwf::game::SP], o.cpu->r[wwf::game::A14]});
        };
    }
};

inline void prepare(wwf::machine::Machine &m)
{
    using namespace wwf;
    auto &c = m.cpu;
    m.snd_count = m.snd_have_high = m.snd_high = 0;
    game::wr_long(&c, m.symbol("_sound_addr"), eq::sys::SOUND);
    game::wr_long(&c, m.symbol("_soundirq_addr"), eq::sys::SOUNDIRQ);
    game::wr_word(&c, m.symbol("SOUNDSUP"), 0);
    for (auto name : {"chan1pri", "chan2pri", "chan3pri", "chan4pri"})
        game::wr_word(&c, m.symbol(name), 0);
}
}

#pragma once
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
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
    m.sound.reply_count = m.sound.have_high = m.sound.high = 0;
    game::wr_long(&c, m.symbol("_sound_addr"), eq::sys::SOUND);
    game::wr_long(&c, m.symbol("_soundirq_addr"), eq::sys::SOUNDIRQ);
    game::wr_word(&c, m.symbol("SOUNDSUP"), 0);
    for (auto name : {"chan1pri", "chan2pri", "chan3pri", "chan4pri"})
        game::wr_word(&c, m.symbol(name), 0);
}

inline bool erase_sound_table(wwf::machine::Machine &m, uint32_t begin, uint32_t end)
{
    using wwf::machine::kRomBase;
    if (begin < kRomBase || end <= begin || (end - kRomBase) / 8 > m.rom.size()) return false;
    std::fill(m.rom.begin() + (begin - kRomBase) / 8, m.rom.begin() + (end - kRomBase) / 8, 0);
    return true;
}

inline bool erase_sound_catalog(wwf::machine::Machine &m)
{
    return erase_sound_table(m, m.symbol("triple_sndtab"), m.symbol("triple_end"));
}

inline bool erase_move_sound_tables(wwf::machine::Machine &m)
{
    using wwf::machine::kRomBase;
    auto valid_range = [&](uint32_t begin, uint32_t end) {
        return begin >= kRomBase && end > begin && (end - kRomBase) / 8 <= m.rom.size();
    };
    const auto defaults = m.symbol("DEFAULT_SOUND_TABLE"), after_moves = m.symbol("table_sound");
    const auto random = m.symbol("__blk205#random_sound_tables"), first_list = m.symbol("__blk205#doink_hdbutt_l");
    if (!valid_range(defaults, after_moves) || !valid_range(random, first_list) || (first_list - random) % 32)
        return false;
    uint32_t after_lists = first_list;
    for (uint32_t row = random; row < first_list; row += 32) {
        const auto list = gsp_rd(&m.cpu, row, 32);
        if (list < first_list || !valid_range(list, list + 16)) return false;
        const auto end = list + 16 * (gsp_rd(&m.cpu, list, 16) + 2);
        if (!valid_range(list, end)) return false;
        after_lists = std::max(after_lists, end);
    }
    auto erase = [&](uint32_t begin, uint32_t end) {
        std::fill(m.rom.begin() + (begin - kRomBase) / 8, m.rom.begin() + (end - kRomBase) / 8, 0);
    };
    erase(defaults, after_moves);
    erase(random, after_lists);
    return true;
}
}

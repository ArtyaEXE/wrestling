#pragma once

#include "game/match_sound_data.h"
#include "sound_writes.h"

namespace sound_bench {

inline uint32_t clip_address(const wwf::machine::Machine &m, wwf::game::sound_data::ClipTable table)
{
    using namespace wwf::game::sound_data;
    return table == ClipTable::none ? 0 : m.symbol(clip_table(table).symbol);
}

inline bool erase_match_sound_tables(wwf::machine::Machine &m)
{
    using namespace wwf::game::sound_data;
    for (const auto &table : kClipTables) {
        const auto address = m.symbol(table.symbol) - table.leading_words * 16;
        if (!erase_sound_table(m, address, address + static_cast<uint32_t>(table.size) * 16)) return false;
    }
    for (const auto &layout : kSpeechLayouts) {
        const auto address = clip_address(m, layout.phrases);
        const auto header = layout.phrases == ClipTable::special_last_stuff ? 32 : 80;
        if (!erase_sound_table(m, address - header, address)) return false;
    }
    const auto finishes = m.symbol("WHICH_WRESTLER_TALKS");
    return erase_sound_table(m, finishes, finishes + static_cast<uint32_t>(std::size(kFinishingSpeech)) * 32);
}

inline bool compare_match_sound_tables(wwf::machine::Machine &m)
{
    using namespace wwf::game::sound_data;
    size_t words = 0;
    for (const auto &table : kClipTables) {
        const auto address = m.symbol(table.symbol) - table.leading_words * 16;
        for (size_t i = 0; i < table.size; ++i) {
            if (table.words[i] != gsp_rd(&m.cpu, address + static_cast<uint32_t>(i) * 16, 16)) {
                std::fprintf(stderr, "match sound table %s differs at word %zu\n", table.symbol, i);
                return false;
            }
        }
        words += table.size;
    }
    for (const auto &layout : kSpeechLayouts) {
        const auto address = clip_address(m, layout.phrases);
        const bool has_request_header = layout.phrases != ClipTable::special_last_stuff;
        if (layout.last_row != gsp_rd(&m.cpu, address - 32, 16) || layout.row_bits != gsp_rd(&m.cpu, address - 16, 16) ||
            (has_request_header && (layout.reset != gsp_rd(&m.cpu, address - 80, 16) ||
             clip_address(m, layout.crowd) != gsp_rd(&m.cpu, address - 64, 32)))) {
            std::fprintf(stderr, "match speech header %s differs\n", clip_table(layout.phrases).symbol);
            return false;
        }
    }
    const auto finishes = m.symbol("WHICH_WRESTLER_TALKS");
    for (unsigned i = 0; i < std::size(kFinishingSpeech); ++i) {
        if (clip_address(m, kFinishingSpeech[i]) != gsp_rd(&m.cpu, finishes + i * 32, 32)) {
            std::fprintf(stderr, "match finish speech differs for slot %u\n", i);
            return false;
        }
    }
    std::printf("%zu match sound tables, %zu words, %zu speech headers and %zu finish pointers matched\n",
                std::size(kClipTables), words, std::size(kSpeechLayouts), std::size(kFinishingSpeech));
    return true;
}

} // namespace sound_bench

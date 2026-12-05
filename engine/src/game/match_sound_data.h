#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace wwf::game::sound_data {

enum class ClipTable {
    wail, refusal, choke, scream, blocked, round_intro, pin_prompt, block, flame_hit, flame,
    bone_break, razor_rug, doink_slam,
    push_bret, push_doink, push_shawn, push_razor, push_lex,
    mat_run, mat_bounce, mat_impact,
    credit, vince_move, bad_outlook, randy_move, get_up, repeats,
    lineup_names, lineup_versus, lineup_squared, lineup_matchup,
    climb_ropes, jump_ropes, face_hit, mid_hit, drop_kick, average_move, special_move, thrown_out,
    other_average, nasty_move, setup_move, misses, miss_yoko, reversal, match_over, match_over_dl,
    hart_finishes, razor_finishes, undertaker_finishes, yoko_finishes, shawn_finishes, bam_finishes,
    doink_finishes, luger_finishes,
    special_last_stuff,
    setup_table, crescendo_table, ropes_cheer, crowd_fail, crowd_special, crowd_cheer, crowd_thrown, crowd_ordinary,
    none
};

// Sound command IDs from DCSSOUND.ASM. The repeated speech rows are part
// of the original recent-phrase avoidance loop.
namespace clip_words {

inline constexpr std::array<uint16_t, 9> wail = {0x025f, 0x0270, 0x020d, 0x020d, 0x020d, 0x020d, 0x020d, 0x0000, 0x020d};
inline constexpr std::array<uint16_t, 9> refusal = {0x023c, 0x0281, 0x023c, 0x023c, 0x023c, 0x023c, 0x0219, 0x0000, 0x023c};
inline constexpr std::array<uint16_t, 9> choke = {0x021a, 0x021a, 0x021a, 0x021a, 0x021a, 0x021a, 0x021a, 0x0000, 0x021a};
inline constexpr std::array<uint16_t, 36> scream = {
    0x0265, 0x0266, 0x0262, 0x0263, 0x0268, 0x0269, 0x026f, 0x026c,
    0x0265, 0x0266, 0x0262, 0x0263, 0x0268, 0x0269, 0x026f, 0x026c,
    0x0265, 0x0266, 0x0262, 0x0263, 0x0265, 0x0266, 0x0262, 0x0263,
    0x0071, 0x0072, 0x020a, 0x020c, 0x0000, 0x0000, 0x0000, 0x0000,
    0x0268, 0x0269, 0x026f, 0x026c,
};
inline constexpr std::array<uint16_t, 9> blocked = {0x0236, 0x0280, 0x023d, 0x023e, 0x0284, 0x006a, 0x0212, 0x0000, 0x0287};
inline constexpr std::array<uint16_t, 18> round_intro = {
    0x0134, 0x0000, 0x0135, 0x0000, 0x0136, 0x0000, 0x0138, 0x0137,
    0x0138, 0x0139, 0x013a, 0x0000, 0x013b, 0x0000, 0x02d9, 0x0000,
    0x02da, 0x0000,
};
inline constexpr std::array<uint16_t, 5> pin_prompt = {0x00d3, 0x00d4, 0x00d5, 0x00d3, 0x00d4};
inline constexpr std::array<uint16_t, 3> block = {0x0004, 0x0007, 0x0008};
inline constexpr std::array<uint16_t, 5> flame_hit = {0x009d, 0x009e, 0x009f, 0x00a0, 0x00a1};
inline constexpr std::array<uint16_t, 2> flame = {0x0099, 0x009a};
inline constexpr std::array<uint16_t, 3> bone_break = {0x001d, 0x009b, 0x0098};
inline constexpr std::array<uint16_t, 4> razor_rug = {0x027d, 0x027c, 0x027b, 0x027a};
inline constexpr std::array<uint16_t, 3> doink_slam = {0x0215, 0x0216, 0x0217};

inline constexpr std::array<uint16_t, 2> push_bret = {0x0000, 0x0285};
inline constexpr std::array<uint16_t, 2> push_doink = {0x0000, 0x0282};
inline constexpr std::array<uint16_t, 2> push_shawn = {0x0000, 0x0283};
inline constexpr std::array<uint16_t, 4> push_razor = {0x0002, 0x027e, 0x027f, 0x0280};
inline constexpr std::array<uint16_t, 2> push_lex = {0x0000, 0x0286};

inline constexpr std::array<uint16_t, 3> mat_run = {0x00c0, 0x00c2, 0x00c0};
inline constexpr std::array<uint16_t, 3> mat_bounce = {0x00c0, 0x00c2, 0x000d};
inline constexpr std::array<uint16_t, 3> mat_impact = {0x0076, 0x0077, 0x0078};

inline constexpr std::array<uint16_t, 9> credit = {0x016d, 0x0169, 0x016b, 0x016e, 0x0168, 0x016a, 0x0167, 0x0000, 0x016c};
inline constexpr std::array<uint16_t, 9> vince_move = {0x010f, 0x010b, 0x010c, 0x0110, 0x010a, 0x010d, 0x0109, 0x0000, 0x010e};
inline constexpr std::array<uint16_t, 9> bad_outlook = {0x02bb, 0x02b7, 0x02b8, 0x02be, 0x02b6, 0x02b9, 0x02b4, 0x0000, 0x02ba};
inline constexpr std::array<uint16_t, 9> randy_move = {0x01e1, 0x01dd, 0x01de, 0x01e2, 0x01db, 0x01df, 0x01dc, 0x0000, 0x01e0};
inline constexpr std::array<uint16_t, 9> get_up = {0x02cd, 0x02c9, 0x02ca, 0x02ce, 0x02c8, 0x02cb, 0x02c7, 0x0000, 0x02cc};
inline constexpr std::array<uint16_t, 36> repeats = {
    0x0102, 0x0101, 0x0100, 0x00ff, 0x00ec, 0x00eb, 0x00ea, 0x00e9,
    0x00f6, 0x00f5, 0x00f4, 0x00f3, 0x0106, 0x0105, 0x0104, 0x0103,
    0x00e8, 0x00e7, 0x00e6, 0x00e5, 0x00fa, 0x00f9, 0x00f8, 0x00f7,
    0x00e4, 0x00e3, 0x00e2, 0x00e1, 0x0000, 0x0000, 0x0000, 0x0000,
    0x00fe, 0x00fd, 0x00fc, 0x00fb,
};

inline constexpr std::array<uint16_t, 9> lineup_names = {0x0131, 0x012d, 0x012f, 0x0132, 0x012c, 0x012e, 0x012b, 0x0000, 0x0130};
inline constexpr std::array<uint16_t, 9> lineup_versus = {0x0127, 0x0123, 0x0125, 0x0128, 0x0122, 0x0124, 0x0121, 0x0000, 0x0126};
inline constexpr std::array<uint16_t, 9> lineup_squared = {0x011f, 0x011b, 0x011d, 0x0120, 0x011a, 0x011c, 0x0119, 0x0000, 0x011e};
inline constexpr std::array<uint16_t, 9> lineup_matchup = {0x0117, 0x0113, 0x0115, 0x0118, 0x0112, 0x0114, 0x0111, 0x0000, 0x0116};

inline constexpr std::array<uint16_t, 17> climb_ropes = {
    0x013c, 0x013d, 0x013e, 0x0140, 0x0141, 0x0142, 0x0143, 0x00ef,
    0x01d8, 0x017e, 0x01d2, 0x02de, 0x02dd, 0x013c, 0x013d, 0x013e,
    0x0140,
};
inline constexpr std::array<uint16_t, 22> jump_ropes = {
    0x0145, 0x0146, 0x0147, 0x0000, 0x013f, 0x0000, 0x0144, 0x0000,
    0x014a, 0x0000, 0x01d0, 0x0000, 0x0187, 0x0000, 0x0145, 0x0146,
    0x0147, 0x0000, 0x013f, 0x0000, 0x0144, 0x0000,
};
inline constexpr std::array<uint16_t, 11> face_hit = {
    0x0184, 0x01e8, 0x0184, 0x0184, 0x018b, 0x018f, 0x01eb, 0x0184,
    0x01e7, 0x00f1, 0x018f,
};
inline constexpr std::array<uint16_t, 12> mid_hit = {
    0x0185, 0x0185, 0x01e7, 0x0185, 0x018a, 0x018b, 0x01ec, 0x02ee,
    0x0185, 0x01e7, 0x00f1, 0x02ee,
};
inline constexpr std::array<uint16_t, 19> drop_kick = {
    0x0164, 0xfff9, 0x0153, 0x00f1, 0x0148, 0x0146, 0x013f, 0x01d1,
    0xfffe, 0x0184, 0x018c, 0x018e, 0x018b, 0x02f9, 0x02fc, 0x0164,
    0x0153, 0x018e, 0x00f1,
};
inline constexpr std::array<uint16_t, 22> average_move = {
    0xfffd, 0xfff9, 0x014d, 0x0148, 0x0153, 0x0156, 0x014e, 0x01d3,
    0x017d, 0x018a, 0x01e9, 0x01ea, 0x01ec, 0x018b, 0x018e, 0x01a2,
    0x018c, 0xfffb, 0x018c, 0x014d, 0x0148, 0x0153,
};
inline constexpr std::array<uint16_t, 72> special_move = {
    0xfffd, 0x0000, 0x0164, 0x02e2, 0xfff9, 0x0000, 0x014b, 0x0000,
    0xfffe, 0x0000, 0x014f, 0x0000, 0x0153, 0x0000, 0x0166, 0x0000,
    0x00f1, 0x0000, 0x0149, 0x0000, 0x014b, 0x01d7, 0x014b, 0x01d8,
    0x0150, 0x0000, 0x00ed, 0x0000, 0x0143, 0x02f8, 0x01d6, 0x00ed,
    0x017f, 0x01f3, 0x01d1, 0x0000, 0x0183, 0x01d0, 0x0187, 0x0000,
    0x01d2, 0x0181, 0x0198, 0x01f3, 0x01e5, 0x01a6, 0x01a8, 0x01d7,
    0x01a3, 0x02f2, 0x0198, 0x0000, 0x01f5, 0x0000, 0x01f6, 0x0000,
    0x0164, 0x02db, 0x02f3, 0x0000, 0x02f9, 0x0000, 0x0188, 0x0000,
    0x0164, 0x0000, 0x014b, 0x0000, 0x014f, 0x0000, 0x0153, 0x0000,
};
inline constexpr std::array<uint16_t, 17> thrown_out = {
    0x0154, 0xfffe, 0x0156, 0x0160, 0x0166, 0x0148, 0x017f, 0x01e8,
    0x018a, 0x01e9, 0x0180, 0x018d, 0x02dc, 0x0154, 0x0156, 0x0160,
    0x0166,
};
inline constexpr std::array<uint16_t, 17> other_average = {
    0xfffe, 0x0156, 0x0160, 0x0166, 0x0148, 0x017f, 0x01e8, 0x018a,
    0x01e9, 0x0180, 0x018d, 0x02eb, 0x02fc, 0x0180, 0x0156, 0x0160,
    0x0166,
};
inline constexpr std::array<uint16_t, 44> nasty_move = {
    0x01ed, 0x019d, 0x019c, 0x01f0, 0x019e, 0x01f2, 0x019f, 0x02fe,
    0x01a0, 0x0000, 0x01a1, 0x02f7, 0x01a3, 0x01f8, 0x01e5, 0x019f,
    0x01ac, 0x0000, 0x02e8, 0x0000, 0x02e1, 0x02e3, 0x02f1, 0x0000,
    0x02eb, 0x0000, 0x0164, 0x02e2, 0x0164, 0x02db, 0x02e3, 0x0000,
    0x0302, 0x019d, 0x02de, 0x0000, 0x01ed, 0x019d, 0x019c, 0x01f0,
    0x019e, 0x01f2, 0x019f, 0x0000,
};
inline constexpr std::array<uint16_t, 21> setup_move = {
    0xfffd, 0xfff9, 0x00ef, 0x0140, 0x013e, 0x0141, 0x0143, 0x0147,
    0x01d2, 0x017e, 0x017d, 0x01f4, 0x01f7, 0x02e6, 0x02de, 0x01ae,
    0x00ef, 0x0140, 0x013e, 0x0141, 0x0143,
};
inline constexpr std::array<uint16_t, 22> misses = {
    0x0159, 0x01a5, 0x015a, 0x0152, 0x00ee, 0x01d4, 0x01d5, 0x00f0,
    0x0182, 0x01e3, 0x00f0, 0x00ee, 0x016f, 0x0170, 0x02e8, 0x02f6,
    0x02e7, 0x02e5, 0x0159, 0x015a, 0x0152, 0x01e4,
};
inline constexpr std::array<uint16_t, 11> miss_yoko = {
    0x00ee, 0x01d4, 0x016f, 0x0170, 0x00f0, 0x0182, 0x02fd, 0x00ee,
    0x01d4, 0x016f, 0x0170,
};
inline constexpr std::array<uint16_t, 19> reversal = {
    0x015f, 0x0155, 0x0151, 0x014a, 0x00ee, 0x015c, 0x01d4, 0x017e,
    0x01da, 0x019a, 0x01a2, 0x01a6, 0x019b, 0x02de, 0x02fb, 0x015f,
    0x0155, 0x0151, 0x014a,
};
inline constexpr std::array<uint16_t, 11> match_over = {
    0x0129, 0x012a, 0x02fa, 0x02fb, 0x02fe, 0x01bc, 0x0301, 0x012a,
    0x02fa, 0x02fb, 0x02fe,
};
inline constexpr std::array<uint16_t, 8> match_over_dl = {0xffff, 0x00ed, 0x02f4, 0x02f5, 0xffff, 0x00ed, 0x02f4, 0x02f5};

inline constexpr std::array<uint16_t, 1> hart_finishes = {0x0238};
inline constexpr std::array<uint16_t, 1> razor_finishes = {0x005a};
inline constexpr std::array<uint16_t, 1> undertaker_finishes = {0x0000};
inline constexpr std::array<uint16_t, 1> yoko_finishes = {0x0000};
inline constexpr std::array<uint16_t, 2> shawn_finishes = {0x0060, 0x0061};
inline constexpr std::array<uint16_t, 3> bam_finishes = {0x0066, 0x0067, 0x006f};
inline constexpr std::array<uint16_t, 1> doink_finishes = {0x0056};
inline constexpr std::array<uint16_t, 2> luger_finishes = {0x01f3, 0x0000};

inline constexpr std::array<uint16_t, 11> special_last_stuff = {
    0x015e, 0x01d9, 0x0171, 0x017a, 0x017b, 0x01e6, 0x02f9, 0x015e,
    0x01d9, 0x0171, 0x017a,
};

inline constexpr std::array<uint16_t, 17> setup_table = {
    0x0003, 0x080e, 0x0038, 0x0003, 0x0000, 0x0802, 0x002b, 0x0003,
    0x0000, 0x0808, 0x0096, 0x0003, 0x0000, 0x0809, 0x0074, 0x0003,
    0x0000,
};
inline constexpr std::array<uint16_t, 5> crescendo_table = {0x0000, 0x080e, 0x0038, 0x0005, 0x02bc};
inline constexpr std::array<uint16_t, 13> ropes_cheer = {
    0x0002, 0x0805, 0x0064, 0x0005, 0x0258, 0x080c, 0x0044, 0x0005,
    0x0258, 0x0802, 0x002b, 0x0005, 0x0258,
};
inline constexpr std::array<uint16_t, 13> crowd_fail = {
    0x0002, 0x080f, 0x0040, 0x0005, 0x0258, 0x0801, 0x0037, 0x0005,
    0x0258, 0x0800, 0x0062, 0x0005, 0x0258,
};
inline constexpr std::array<uint16_t, 13> crowd_special = {
    0x0002, 0x0810, 0x0092, 0x0003, 0x0000, 0x0803, 0x003a, 0x0003,
    0x0000, 0x080a, 0x00c8, 0x0003, 0x0000,
};
inline constexpr std::array<uint16_t, 21> crowd_cheer = {
    0x0004, 0x0809, 0x0074, 0x0005, 0x0258, 0x0805, 0x0064, 0x0005,
    0x0258, 0x0806, 0x008e, 0x0005, 0x0258, 0x0807, 0x0065, 0x0005,
    0x0258, 0x080d, 0x004f, 0x0005, 0x0258,
};
inline constexpr std::array<uint16_t, 9> crowd_thrown = {0x0001, 0x0810, 0x0092, 0x0002, 0x0000, 0x0805, 0x0064, 0x0002, 0x0000};
inline constexpr std::array<uint16_t, 9> crowd_ordinary = {0x0001, 0x0810, 0x0092, 0x0006, 0x00fa, 0x0805, 0x0064, 0x0006, 0x00fa};
} // namespace clip_words

struct ClipTableData {
    const char *symbol;
    const uint16_t *words;
    size_t size;
    uint32_t leading_words;
};

template<size_t Size>
constexpr ClipTableData clip_data(const char *symbol, const std::array<uint16_t, Size> &words, uint32_t leading = 0)
{
    return {symbol, words.data(), Size, leading};
}

inline constexpr std::array<ClipTableData, static_cast<size_t>(ClipTable::none)> kClipTables = {{
    clip_data("WHICH_WAIL", clip_words::wail),
    clip_data("WHICH_NONO", clip_words::refusal),
    clip_data("WHICH_CHOKE", clip_words::choke),
    clip_data("WHICH_SCREAM", clip_words::scream),
    clip_data("WHICH_BLOCK_SPEECH", clip_words::blocked),
    clip_data("RAND_START_2_3", clip_words::round_intro),
    clip_data("WHICH_PIN_HIM", clip_words::pin_prompt),
    clip_data("BLOCK_SOUNDS", clip_words::block),
    clip_data("FLAME_HIT_SOUNDS", clip_words::flame_hit),
    clip_data("FLAME_SOUNDS", clip_words::flame),
    clip_data("BONE_BREAK_SOUNDS", clip_words::bone_break),
    clip_data("RAZOR_RUG_TABLE", clip_words::razor_rug),
    clip_data("DOINK_WHICH_SLAM", clip_words::doink_slam),

    clip_data("BRET_WHICH", clip_words::push_bret, 1),
    clip_data("DOINK_WHICH", clip_words::push_doink, 1),
    clip_data("SHAWN_WHICH", clip_words::push_shawn, 1),
    clip_data("RAZOR_WHICH", clip_words::push_razor, 1),
    clip_data("LEX_WHICH", clip_words::push_lex, 1),

    clip_data("small_run_sounds", clip_words::mat_run),
    clip_data("small_bounce_sounds", clip_words::mat_bounce),
    clip_data("MAT_HITS", clip_words::mat_impact),

    clip_data("GIVE_CREDIT_TO", clip_words::credit),
    clip_data("VERY_IMPRESSIVE_MOVE", clip_words::vince_move),
    clip_data("IT_DOESNT_LOOK_GOOD_FOR", clip_words::bad_outlook),
    clip_data("VERY_IMPRESSIVE_MOVE_R", clip_words::randy_move),
    clip_data("GIDDUP_ALL", clip_words::get_up),
    clip_data("ASCENDING_TABLE", clip_words::repeats),

    clip_data("WHICH_WRESTLER", clip_words::lineup_names),
    clip_data("VERSUS_TAB", clip_words::lineup_versus),
    clip_data("SQUARED_TAB", clip_words::lineup_squared),
    clip_data("MATCHUP_TAB", clip_words::lineup_matchup),

    clip_data("CLIMB_ROPES", clip_words::climb_ropes),
    clip_data("JUMP_ROPES", clip_words::jump_ropes),
    clip_data("FACE_HIT", clip_words::face_hit),
    clip_data("MID_HIT", clip_words::mid_hit),
    clip_data("DROP_KICK", clip_words::drop_kick),
    clip_data("AVERAGE_MOVE", clip_words::average_move),
    clip_data("SPECIAL_MOVE", clip_words::special_move),
    clip_data("THROWN_OUT", clip_words::thrown_out),
    clip_data("OTHER_AVERAGE", clip_words::other_average),
    clip_data("NASTY_MOVE", clip_words::nasty_move),
    clip_data("SETUP_MOVE", clip_words::setup_move),
    clip_data("MISSES", clip_words::misses),
    clip_data("MISS_YOKO", clip_words::miss_yoko),
    clip_data("REVERSAL", clip_words::reversal),
    clip_data("MATCH_OVER", clip_words::match_over),
    clip_data("MATCH_OVER_DL", clip_words::match_over_dl),

    clip_data("HART_FINISHES", clip_words::hart_finishes),
    clip_data("RAZOR_FINISHES", clip_words::razor_finishes),
    clip_data("UNDERTAKER_FINISHES", clip_words::undertaker_finishes),
    clip_data("YOKO_FINISHES", clip_words::yoko_finishes),
    clip_data("SHAWN_FINISHES", clip_words::shawn_finishes),
    clip_data("BAM_FINISHES", clip_words::bam_finishes),
    clip_data("DOINK_FINISHES", clip_words::doink_finishes),
    clip_data("LUGER_FINISHES", clip_words::luger_finishes),

    clip_data("SPECIAL_LAST_STUFF", clip_words::special_last_stuff),

    clip_data("SETUP_TABLE", clip_words::setup_table, 1),
    clip_data("CRESCENDO_TABLE", clip_words::crescendo_table, 1),
    clip_data("ROPES_CHEER", clip_words::ropes_cheer, 1),
    clip_data("CROWD_FAIL", clip_words::crowd_fail, 1),
    clip_data("CROWD_SPECIAL", clip_words::crowd_special, 1),
    clip_data("CROWD_CHEER", clip_words::crowd_cheer, 1),
    clip_data("CROWD_THROWN", clip_words::crowd_thrown, 1),
    clip_data("CROWD_ORDINARY", clip_words::crowd_ordinary, 1),
}};
static_assert(std::size(kClipTables) == static_cast<size_t>(ClipTable::none));

// The fourth slam reads past the three clips into the first word of DO_CHOKE.
inline constexpr uint16_t kFourthDoinkSlamWord = 0x0d3f;

constexpr const ClipTableData &clip_table(ClipTable table) { return kClipTables[static_cast<size_t>(table)]; }

inline std::optional<uint16_t> clip_word(ClipTable table, uint32_t base, uint32_t address)
{
    if (table != ClipTable::none) {
        const auto &data = clip_table(table);
        const auto offset = address - base + 16 * data.leading_words;
        const auto index = offset / 16;
        if (!(offset & 15) && index < data.size) return data.words[index];
    }
    return std::nullopt;
}

struct SpeechLayout {
    ClipTable phrases, crowd;
    uint16_t reset, last_row, row_bits;
};

inline constexpr std::array<SpeechLayout, 25> kSpeechLayouts = {{
    {ClipTable::climb_ropes, ClipTable::crescendo_table, 0xffff, 12, 16},
    {ClipTable::jump_ropes, ClipTable::ropes_cheer, 0x0000, 6, 32},
    {ClipTable::face_hit, ClipTable::crowd_ordinary, 0x0000, 7, 16},
    {ClipTable::mid_hit, ClipTable::crowd_ordinary, 0x0000, 7, 16},
    {ClipTable::drop_kick, ClipTable::crowd_cheer, 0x0000, 14, 16},
    {ClipTable::average_move, ClipTable::crowd_cheer, 0x0000, 17, 16},
    {ClipTable::special_move, ClipTable::crowd_special, 0x0000, 31, 32},
    {ClipTable::thrown_out, ClipTable::crowd_thrown, 0xffff, 12, 16},
    {ClipTable::other_average, ClipTable::crowd_thrown, 0xffff, 12, 16},
    {ClipTable::nasty_move, ClipTable::crowd_fail, 0xffff, 17, 32},
    {ClipTable::setup_move, ClipTable::setup_table, 0x0000, 15, 16},
    {ClipTable::misses, ClipTable::crowd_fail, 0xffff, 17, 16},
    {ClipTable::miss_yoko, ClipTable::none, 0xffff, 6, 16},
    {ClipTable::reversal, ClipTable::crowd_cheer, 0x0000, 14, 16},
    {ClipTable::match_over, ClipTable::none, 0xffff, 6, 16},
    {ClipTable::match_over_dl, ClipTable::none, 0xffff, 3, 16},
    {ClipTable::hart_finishes, ClipTable::none, 0xff8b, 0, 16},
    {ClipTable::razor_finishes, ClipTable::none, 0x0238, 0, 16},
    {ClipTable::undertaker_finishes, ClipTable::none, 0x005a, 0, 16},
    {ClipTable::yoko_finishes, ClipTable::none, 0x0000, 0, 16},
    {ClipTable::shawn_finishes, ClipTable::none, 0x0000, 1, 16},
    {ClipTable::bam_finishes, ClipTable::none, 0x0061, 2, 16},
    {ClipTable::doink_finishes, ClipTable::none, 0x006f, 0, 16},
    {ClipTable::luger_finishes, ClipTable::none, 0x0056, 0, 16},
    {ClipTable::special_last_stuff, ClipTable::none, 0x013e, 6, 16},
}};

inline constexpr std::array<ClipTable, 7> kPersonalSpeech = {{
    ClipTable::credit, ClipTable::vince_move, ClipTable::none, ClipTable::bad_outlook,
    ClipTable::randy_move, ClipTable::get_up, ClipTable::repeats
}};

inline constexpr std::array<ClipTable, 9> kFinishingSpeech = {{
    ClipTable::hart_finishes, ClipTable::razor_finishes, ClipTable::undertaker_finishes,
    ClipTable::yoko_finishes, ClipTable::shawn_finishes, ClipTable::bam_finishes,
    ClipTable::doink_finishes, ClipTable::none, ClipTable::luger_finishes
}};

} // namespace wwf::game::sound_data

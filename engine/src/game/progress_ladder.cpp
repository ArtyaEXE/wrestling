// PROGRESS.ASM: the ladder of opponents (built at random for each game, the multi-wrestler matches scrambled,
// the final battle and royal rumble lineups), and the ladder page's bits: the chips climbed, the flashing one,
// the games / streak counts and the best initials.
#include "game/progress_ladder.h"
#include "game/crowd_tracks.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/cmos.h"
#include "game/text_render.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
constexpr uint32_t kEntries = 15;

struct {
    uint32_t ladder, current, temp, temp_end, final_lineup, final_ptr, belt, index1, index2, pstatus, pcnt,
        table_icont, table_champ, bits[2], flash_bits[2], genb, flash_anim, match_cnt, streak[2],
        spacing, ascii, space, x, y, palette, z, buffer, win_ascii, win_font,
        wsf14, yellow, origin[2], objects, flash_process, num_opps;
} a;

native::Probe next_entry("NEXT_IN_LADDER"), next_single("NEXT_IN_LADDER: one opponent"),
    shawn_first("NEXT_IN_LADDER: Shawn moved"), shawn_second("NEXT_IN_LADDER: Shawn moved to third"),
    scramble("scramble_table_entry"), three_doinks("scramble_table_entry: three Doinks"),
    final_match("scramble_table_entry: the final battle"), last_match("scramble_table_entry: last match excluded"),
    repick("scramble_table_entry: a repeat picked again"), royal("get_royal_lineup"),
    royal_swap("get_royal_lineup: humans in the first pair"), royal_rotate("get_royal_lineup: still, rotated"),
    table("INIT_LADDER_TABLE"), reshuffle("FETCH_NEXT_OPPONENT: all used, shuffled again"),
    rel_off("scrn_rel_off"), bits("DO_LADDER_BITS"), max_games("DO_LADDER_BITS: 999 games"),
    p2_streak("DO_LADDER_BITS: player 2's streak"), flipped("CREATE_PART: flipped"), flash("FLASH_THIS_BIT");

uint32_t ld(gsp_t *c, uint32_t at) { return load_field(c, at, 1); }
void st(gsp_t *c, uint32_t at, uint32_t v) { store_field(c, at, 1, v); }

template <int... Regs>
void push_sp(gsp_t *c)
{
    for (int reg : {Regs...}) {
        set_stack_pointer(c, stack_pointer(c) - 32);
        wr_long(c, stack_pointer(c), c->r[reg]);
    }
}
template <int... Regs>
void pull_sp(gsp_t *c)
{
    constexpr int regs[] = {Regs...};
    for (int i = static_cast<int>(sizeof...(Regs)) - 1; i >= 0; --i) {
        c->r[regs[i]] = rd_long(c, stack_pointer(c));
        set_stack_pointer(c, stack_pointer(c) + 32);
    }
}

}  // namespace

// INIT_TEMP_TABLE: TEMP_LADDER 7, 6, ... 0.
void initialize_temporary_ladder(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = 8;
    r[A2] = a.temp;
    do {
        write_raw(c, r[A2], 8, r[A1] - 1);
        r[A2] += 8;
    } while (--r[A1]);
}

namespace {
// RANDOMIZE_ORDER: TEMP_LADDER shuffled (a2 back at its start; a10 kept).
void shuffle(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A10]);
    r[A2] = a.temp;
    r[A10] = 7;
    do {
        r[A0] = r[A10];
        draw_zero_to(c, r[A0]);
        r[A3] = gsp_add(c, r[A0] << 3, r[A2], 0);
        r[A14] = gsp_sext(read_raw(c, r[A2], 8), 8);
        write_raw(c, r[A2], 8, read_raw(c, r[A3], 8));
        write_raw(c, r[A3], 8, r[A14]);
        r[A2] += 8;
        r[A10] = gsp_sub(c, r[A10], 1, 0);
    } while (static_cast<int32_t>(r[A10]) >= 0);
    r[A2] = a.temp;
    r[A10] = restore_register(c);
}

// FETCH_NEXT_OPPONENT: a11 the next of TEMP_LADDER (a2), shuffled again when all are used.
void next_opponent(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = gsp_sext(read_raw(c, r[A2], 8), 8);
    r[A2] += 8;
    if (r[A2] == a.temp_end) {
        native::hit(reshuffle);
        shuffle(c);
    }
}

// INIT_LADDER: the ladder cleared.
void clear_ladder(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = kEntries;
    r[A6] = a.ladder;
    r[A2] = 0;
    do {
        st(c, r[A6], 0);
        r[A6] += 32;
    } while (--r[A1]);
}

} // namespace

// INIT_LADDER_TABLE: the ladder from the belt's table (runs of entries with 1-3 opponents) and the shuffled eight.
bool init_ladder_table(gsp_t *c)
{
    auto &r = c->r;
    native::hit(table);
    push_sp<A0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A14>(c);
    {
        const Frame f(c);
        clear_ladder(c);
    }
    r[A6] = a.ladder - 0x20;
    st(c, a.current, r[A6]);
    r[A6] += 0x20;
    {
        const Frame f(c);
        initialize_temporary_ladder(c);
    }
    {
        const Frame f(c);
        shuffle(c);
    }
    r[A7] = rd_word(c, a.belt) ? a.table_champ : a.table_icont;
    for (;;) {
        r[A8] = rd_word(c, r[A7]);
        r[A7] += 16;
        if (r[A8] >> 31) break;
        r[A9] = rd_word(c, r[A7]);
        r[A7] += 16;
        do {
            r[A10] = r[A9];
            write_raw(c, r[A6] + 24, 8, r[A10]);
            for (uint32_t at = 0; at < 24; at += 8) {
                {
                    const Frame f(c);
                    next_opponent(c);
                }
                write_raw(c, r[A6] + at, 8, r[A11]);
                if (at == 16) break;
                r[A10] = gsp_sub(c, r[A10], 1, 0);
                if (r[A10] == 0) break;
            }
            r[A6] += 32;
        } while (--r[A8]);
    }
    pull_sp<A0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A14>(c);
    return true;
}

// get_rnd_wrestler: a0 a random one of the wrestlers not in mask a7 (a8 of them excluded).
void choose_available_wrestler(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = gsp_sub(c, 7, r[A8], 0);
    draw_zero_to(c, r[A0]);
    r[A0] = gsp_add(c, r[A0], 1, 0);
    r[A14] = 0xFFFFFFFFu;
    do {
        do {
            r[A14] = gsp_add(c, r[A14], 1, 0);
        } while ((r[A7] >> (r[A14] & 31)) & 1);
    } while (--r[A0]);
    r[A0] = r[A14];
    set_result_flags(c, r[A0]);
}

namespace {
// get_final_lineup: the eight shuffled into FINAL_BATTLE_LINEUP, -1 after them.
void final_lineup(gsp_t *c)
{
    auto &r = c->r;
    {
        const Frame f(c);
        initialize_temporary_ladder(c);
    }
    {
        const Frame f(c);
        shuffle(c);
    }
    r[A0] = a.temp;
    r[A1] = a.final_lineup;
    for (int i = 0; i < 2; ++i) {
        st(c, r[A1], ld(c, r[A0]));
        r[A0] += 32;
        r[A1] += 32;
    }
    r[A14] = 0xFFFFFFFFu;
    wr_word(c, r[A1], r[A14]);
}

// scramble_table_entry: lineup a1 (count in the top byte) of ladder entry a10 made up at random: not the human,
// not those of the last match; one time in 32 three Doinks; the final battle from a new final lineup.
void scramble_entry(gsp_t *c)
{
    auto &r = c->r;
    native::hit(scramble);
    push_sp<A0, A2, A3, A4, A5, A6, A7, A8>(c);
    r[A14] = rd_word(c, a.pstatus);
    r[A6] = rd_word(c, (r[A14] >> 1) & 1 ? a.index2 : a.index1);
    r[A2] = gsp_srl(c, r[A1], 24);
    bool random = true;
    if (r[A2] == 3) {
        bool final = false;
        if (rd_word(c, a.belt)) {
            r[A14] = ld(c, a.current);
            final = r[A14] == a.ladder + (eq::progress_asm::FINAL_BATTLE - 2) * 0x20;
        }
        if (final) {
            native::hit(final_match);
            {
                const Frame f(c);
                final_lineup(c);
            }
            r[A0] = a.final_lineup;
            r[A1] = (ld(c, r[A0]) & 0x00FFFFFFu) | 0x03000000u;
            r[A0] += 3 * 8;
            st(c, a.final_ptr, r[A0]);
            random = false;
        } else {
            r[A14] = rd_word(c, a.pcnt) & 31;
            if (!r[A14]) {
                native::hit(three_doinks);
                r[A1] = 0x03060606u;
                random = false;
            }
        }
    }
    if (random) {
        r[A7] = 0;
        r[A14] = 1u << (r[A6] & 31);
        r[A7] |= r[A14];
        if (r[A10] != a.ladder) {
            native::hit(last_match);
            r[A0] = ld(c, r[A10] - 0x20);
            r[A1] = r[A0] >> 24;
            do {
                const auto n = r[A0] & 31;
                r[A14] = 1u << n;  // RL by a0: only its low 5 bits
                r[A7] |= r[A14];
                r[A0] >>= 8;
            } while (--r[A1]);
        }
        r[A14] = r[A7];
        r[A8] = 0;
        r[A0] = 8;
        do {
            const auto bits = r[A14];
            r[A14] = gsp_srl(c, r[A14], 1);
            if (bits & 1) ++r[A8];
        } while (--r[A0]);
        const auto pick = [&] {
            const Frame f(c);
            choose_available_wrestler(c);
            return r[A0];
        };
        r[A3] = pick();
        r[A4] = pick();
        if (r[A4] == r[A3]) r[A4] = pick();
        r[A5] = pick();
        if (r[A5] == r[A3] || r[A5] == r[A4]) {
            native::hit(repick);
            r[A5] = pick();
        }
        r[A2] <<= 24;
        r[A3] <<= 16;
        r[A4] <<= 8;
        r[A1] = r[A2] | r[A3] | r[A4] | r[A5];
    }
    pull_sp<A0, A2, A3, A4, A5, A6, A7, A8>(c);
}

// NEXT_IN_LADDER: the next ladder entry (a10), a multi-wrestler one scrambled with Shawn put third; CURRENT_LADDER.
void next_in_ladder(gsp_t *c)
{
    auto &r = c->r;
    native::hit(next_entry);
    push_sp<A2, A3, A4, A14>(c);
    r[A10] = gsp_add(c, r[A10], 32, 0);
    r[A1] = ld(c, r[A10]);
    r[A2] = r[A1] & 0xFF000000u;
    if (r[A2] == 0x01000000u) native::hit(next_single);
    else {
        {
            const Frame f(c);
            scramble_entry(c);
        }
        r[A3] = (r[A1] & 0xFFFFu) >> 8;
        r[A4] = (r[A1] >> 16) & 0xFF;
        r[A1] &= 0xFF;
        if (r[A1] == 4) {
            native::hit(shawn_first);
            r[A14] = r[A1];
            r[A1] = r[A3];
            r[A3] = r[A14];
        }
        if (r[A2] != 0x02000000u && r[A3] == 4) {
            native::hit(shawn_second);
            r[A14] = r[A3];
            r[A3] = r[A4];
            r[A4] = r[A14];
        }
        r[A3] <<= 8;
        r[A4] <<= 16;
        r[A1] |= r[A3] | r[A4] | r[A2];
        st(c, r[A10], r[A1]);
    }
    st(c, a.current, r[A10]);
    pull_sp<A2, A3, A4, A14>(c);
}


} // namespace

// get_royal_lineup: a new final lineup with the humans' wrestlers out of the first pair (swapped with the second,
// or rotated).
void royal_lineup(gsp_t *c)
{
    auto &r = c->r;
    native::hit(royal);
    {
        const Frame f(c);
        final_lineup(c);
    }
    r[A1] = rd_word(c, a.index1);
    r[A2] = rd_word(c, a.index2);
    r[A3] = ld(c, a.final_lineup);
    r[A4] = ld(c, a.final_lineup + 0x20);
    const auto human_in_pair = [&] {
        r[A5] = r[A3] & 0xFF;
        r[A6] = (r[A3] & 0xFF00) >> 8;
        return r[A1] == r[A5] || r[A2] == r[A5] || r[A1] == r[A6] || r[A2] == r[A6];
    };
    if (human_in_pair()) {
        native::hit(royal_swap);
        std::swap(r[A3], r[A4]);
        if (human_in_pair()) {
            native::hit(royal_rotate);
            r[A3] = (r[A3] << 16) | (r[A3] >> 16);
        }
    }
    st(c, a.final_lineup, r[A3]);
    st(c, a.final_lineup + 0x20, r[A4]);
}

// scrn_rel_off: every object but the credits off the screen-relative list.
void screen_relative_off(gsp_t *c, uint32_t object_list)
{
    auto &r = c->r;
    native::hit(rel_off);
    r[A14] = object_list;
    for (;;) {
        r[A14] = ld(c, r[A14]);
        if (!r[A14]) break;
        r[A3] = rd_word(c, r[A14] + D::OID);
        if (r[A3] == (eq::game::CREDITID | eq::game::CLSDEAD)) continue;
        r[A3] = rd_word(c, r[A14] + D::OFLAGS) & ~D::M_SCRNREL;
        wr_word(c, r[A14] + D::OFLAGS, r[A3]);
    }
}

namespace {
// CREATE_PART: the part at a9 (x, y, z, palette) with image a2, screen relative (LBAR_GENB flipped).
bool create_part(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A0, A1, A3, A4}) {
        r[reg] = ld(c, r[A9]);
        r[A9] += 32;
    }
    r[B0] = r[A4];
    r[A4] = eq::sys::DMAWNZ | D::M_SCRNREL;
    if (r[A2] == a.genb) {
        native::hit(flipped);
        r[A4] |= D::M_FLIPH;
    }
    r[A5] = eq::game::CLSNEUT;
    r[A6] = r[A7] = 0;
    return call_cpp<begin_palette_object>(c);
}

// MAKE_NEXT_BIT: the parts of list a9 (image, then CREATE_PART's four) up to a 0 image.
bool make_bits(gsp_t *c)
{
    auto &r = c->r;
    for (;;) {
        r[A2] = ld(c, r[A9]);
        r[A9] += 32;
        if (!r[A2]) return true;
        const Frame f(c);
        if (!create_part(c)) return false;
    }
}

// FLASH_THIS_BIT (a process): the flash on the ladder's current bit, round and round.
int flash_bit(gsp_t *c)
{
    native::hit(flash);
    c->r[A1] = a.flash_anim;
    {
        const Frame f(c);
        if (!setup_crowd_animation(c, c->r[A1])) return 1;
    }
    return start_crowd_animation(c, CrowdExit::ladder_bit);
}

// DO_LADDER_BITS: the belt's ladder bits, those climbed, the flashing one; games played, the win streak and the
// best initials of the belt's table.
bool ladder_bits(gsp_t *c)
{
    auto &r = c->r;
    native::hit(bits);
    const bool champ = rd_word(c, a.belt) != 0;
    r[A9] = a.bits[champ];
    {
        const Frame f(c);
        if (!make_bits(c)) return false;
    }
    r[A9] = a.flash_bits[champ];
    r[A10] = gsp_srl(c, ld(c, a.current) - (a.ladder - 0x20), 5);
    do {
        r[A2] = ld(c, r[A9]);
        r[A9] += 32;
        const Frame f(c);
        if (!create_part(c)) return false;
    } while (--r[A10]);
    if (!create(c, eq::game::ZSHIFT_PID, a.flash_process)) return false;
    r[A0] = rd_word(c, a.match_cnt);
    if (r[A0] > 999) {
        native::hit(max_games);
        r[A0] = 999;
    }
    const auto count = [&](uint32_t value, uint32_t x, uint32_t y, bool font) {
        r[A0] = value;
        if (!call_cpp<format_decimal_text>(c, {{A1, 9999999}})) return false;
        r[A0] = 2;
        wr_word(c, a.spacing, 2);
        if (!call_cpp<copy_formatted_text>(c)) return false;
        if (font) {
            store_field(c, a.ascii, 1, a.win_ascii);
            wr_word(c, a.space, 3);
        }
        wr_word(c, a.x, x);
        wr_word(c, a.y, y);
        if (font) {
            r[A11] = a.win_font;
            store_field(c, a.palette, 1, r[A11]);
        }
        Frame frame(c);
        return print_left_text(c, a.buffer);
    };
    if (!count(r[A0], 5 + 76, 30 + 19 + 3 + 2, true)) return false;
    r[A0] = rd_word(c, a.streak[0]);
    if (!r[A0]) {
        native::hit(p2_streak);
        r[A0] = rd_word(c, a.streak[1]);
    }
    if (!count(r[A0], 5 + 7 + 50, 30 + 19 + 4 + 12 + 3, false)) return false;
    r[A7] = a.origin[champ] + eq::link::HS_SIZE + 64;
    r[A1] = a.buffer;
    r[A2] = 5;
    do {
        read_cmos(c, CmosSize::byte, true);
        write_raw(c, r[A1], 8, r[A0]);
        r[A1] += 8;
    } while (--r[A2]);
    r[A0] = 0;
    write_raw(c, r[A1], 8, 0);
    store_field(c, a.ascii, 1, a.wsf14);
    wr_word(c, a.x, 0x15F);
    wr_word(c, a.y, 30 + 19 + 12 + 3);
    store_field(c, a.z, 1, 0x1901);
    r[A11] = a.yellow;
    store_field(c, a.palette, 1, r[A11]);
    return call_cpp<print_centered_buffer_with_z>(c);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
template <void (*F)(gsp_t *)>
int leaf(gsp_t *c)
{
    F(c);
    return returns(c);
}
} // namespace


void count_ladder_opponents(gsp_t *c)
{
    c->r[A3] = gsp_srl(c, c->r[A1], 24);
    wr_word(c, a.num_opps, c->r[A3]);
}

void advance_ladder(gsp_t *c) { next_in_ladder(c); }

void bind_ladder_table(const Symbols &s)
{
    bind_random(s);
    a.ladder = s("LADDER");
    a.current = s("CURRENT_LADDER");
    a.temp = s("TEMP_LADDER");
    a.temp_end = s("TEMP_LADDER_END");
    a.belt = s("belt_type");
    a.table_icont = s("LADDER_TABLE_ICONT");
    a.table_champ = s("LADDER_TABLE_WCHAMP");
    a.final_lineup = s("FINAL_BATTLE_LINEUP");
    a.final_ptr = s("FINAL_PTR");
    a.index1 = s("index1");
    a.index2 = s("index2");
}

bool draw_ladder_bits(gsp_t *c) { return ladder_bits(c); }

void bind_ladder_display(const Symbols &s)
{
    bind_text_render(s);
    bind_ladder_table(s);
    bind_object_lists(s);
    bind_process_lists(s);
    a.pstatus = s("PSTATUS");
    a.pcnt = s("PCNT");
    a.bits[0] = s("INTER_BITS_LIST");
    a.bits[1] = s("CHAMP_BITS_LIST");
    a.flash_bits[0] = s("INTER_FLASH_BITS");
    a.flash_bits[1] = s("CHAMP_FLASH_BITS");
    a.genb = s("LBAR_GENB");
    a.flash_anim = s("FLASH_BIT_ANIM");
    a.flash_process = s("FLASH_THIS_BIT");
    a.match_cnt = s("match_cnt");
    a.streak[0] = s("p1winstreak");
    a.streak[1] = s("p2winstreak");
    a.spacing = s("mess_spacing");
    a.ascii = s("message_ascii");
    a.space = s("mess_space_width");
    a.x = s("mess_cursx");
    a.y = s("mess_cursy");
    a.palette = s("message_palette");
    a.z = s("mess_z");
    a.buffer = s("message_buffer");
    a.win_ascii = s("win_ascii");
    a.win_font = s("WINFONT");
    a.wsf14 = s("wsf14_ascii");
    a.yellow = s("WSF_Y_P");
    a.origin[0] = eq::link::INTER_TAB_ORIGIN;
    a.origin[1] = eq::link::BEATEN_TAB_ORIGIN;
    a.num_opps = s("NUM_OPPS");
    a.objects = s("OBJLST");
}

int replay_ladder_flash(gsp_t *c) { return flash_bit(c); }

bool register_progress_ladder(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_ladder_display(s);
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"NEXT_IN_LADDER", leaf<next_in_ladder>},
        {"NUM_OF_OPPS", leaf<count_ladder_opponents>},
        {"get_royal_lineup", leaf<royal_lineup>},
        {"get_final_lineup", leaf<final_lineup>},
        {"INIT_LADDER_TABLE", [](gsp_t *c) { init_ladder_table(c); return returns(c); }},
        {"FETCH_NEXT_OPPONENT", leaf<next_opponent>},
        {"INIT_LADDER", leaf<clear_ladder>},
        {"INIT_TEMP_TABLE", leaf<initialize_temporary_ladder>},
        {"RANDOMIZE_ORDER", leaf<shuffle>},
        {"scramble_table_entry", leaf<scramble_entry>},
        {"get_rnd_wrestler", leaf<choose_available_wrestler>},
        {"scrn_rel_off", [](gsp_t *c){ screen_relative_off(c, a.objects); return returns(c); }},
        {"DO_LADDER_BITS", entry<ladder_bits>},
        {"MAKE_NEXT_BIT", entry<make_bits>},
        {"CREATE_PART", entry<create_part>},
        {"FLASH_THIS_BIT", flash_bit},
        {"PROGRESS::FLASH_THIS_BIT.after_anim_crowd", flash_bit},  // JSRP back: JRUC FLASH_THIS_BIT
    };
    if (!error.empty()) return false;
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

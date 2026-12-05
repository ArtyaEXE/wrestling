#include "../machine_compare.h"
#include "game/high_scores.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
constexpr auto cell = eq::link::C_BYTE_SIZE;
constexpr auto size = eq::link::HS_SIZE;
enum class Damage { none, checksum, digit, initial, last_row, adjacent, below_limit, at_limit, bad_factory };

void seal(gsp_t *c, uint32_t row)
{
    unsigned sum = 0;
    for (unsigned i = 0; i < 9; ++i) sum += gsp_rd(c, row + i * cell, 8);
    gsp_wr(c, row + 9 * cell, 8, ~sum);
}

// Consecutive rows have distinct initials. The increasing BCD scores exercise the original's disabled order check.
void seed(gsp_t *c, uint32_t descriptor, Damage damage)
{
    const auto base = rd_long(c, descriptor), last = rd_word(c, descriptor + 0x20);
    const auto limit = rd_word(c, descriptor + 0x70);
    for (unsigned i = 0; i <= last; ++i) {
        const auto row = base + i * size;
        for (unsigned j = 0; j < 4; ++j) gsp_wr(c, row + j * cell, 8, j == 3 ? (i / 10) * 16 + i % 10 : 0);
        const char initials[] = " .!?%";
        for (unsigned j = 0; j < 5; ++j)
            gsp_wr(c, row + (4+j)*cell, 8, j == 0 && i % 2 ? 'A' + i % 26 : initials[j]);
        seal(c, row);
    }
    const auto row = base + size;
    if (damage == Damage::digit || damage == Damage::initial) {
        if (damage == Damage::digit) gsp_wr(c, row, 8, 0xa0);
        else gsp_wr(c, row + 5*cell, 8, 'a');
        seal(c, row);
    } else {
        unsigned count = 1;
        switch (damage) {
        case Damage::none: count = 0; break;
        case Damage::adjacent: count = 2; break;
        case Damage::below_limit: count = limit - 1; break;
        case Damage::at_limit:
        case Damage::bad_factory: count = limit; break;
        default: break;
        }
        for (unsigned i = 0; i < count && i < last; ++i) {
            const auto ck = base + (damage == Damage::last_row ? last : i+1)*size + 9*cell;
            gsp_wr(c, ck, 8, gsp_rd(c, ck, 8) ^ 1);
        }
    }
    if (damage == Damage::bad_factory) wr_long(c, descriptor + 0x50, machine::kRamBase + 0x50000);
}
}

int check_validation()
{
    machine::Machine original, native;
    std::string error;
    if (!original.init("../../xlat", error) || !native.init("../../xlat", error)) return 2;
    unsigned cases = 0;
    for (const char *name : {"PIN_SPEED_TAB","STREAK_TAB","BEATEN_TAB","INTER_TAB","TAG_TAB"}) {
        for (auto damage : {Damage::none, Damage::checksum, Damage::digit, Damage::initial, Damage::last_row,
                            Damage::adjacent, Damage::below_limit, Damage::at_limit, Damage::bad_factory}) {
            for (auto *m : {&original, &native}) {
                auto &c = m->cpu;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                std::fill(m->ram.begin(), m->ram.end(), 0);
                std::fill(m->cmos.begin(), m->cmos.end(), 0x5a);
                gsp_set_st(&c, 0xf0000030u);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x12340000+i;
                c.r[SP] = eq::sys::STCKST;
                const auto src = m->symbol(name), descriptor = machine::kRamBase + 0x40000;
                for (unsigned off = 0; off < 0x80; off += 16) wr_word(&c, descriptor+off, rd_word(&c, src+off));
                c.r[A8] = descriptor;
                seed(&c, descriptor, damage);
                if (m == &original) {
                    if (!gsp_call(&c, m->symbol("VAL_TAB"))) return 2;
                } else validate_score_table(&c, descriptor, m->symbol("BAD_AUD"));
            }
            if (original.cmos != native.cmos || !machine_comparison::same(original, native) ||
                (damage == Damage::bad_factory && !native.cpu.c)) {
                std::fprintf(stderr, "Score validation %s damage %d CMOS=%d flags=%08x/%08x\n",
                             name, int(damage), original.cmos == native.cmos,
                             gsp_get_st(&original.cpu), gsp_get_st(&native.cpu));
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u score validation cases matched the original\n", cases);
    return 0;
}

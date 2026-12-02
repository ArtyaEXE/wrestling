// HSTD.ASM: VAL_TAB validates slots 1..last. Slot zero is the factory filler.
#include "game/high_scores.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
constexpr uint32_t cell = eq::link::C_BYTE_SIZE;
constexpr uint32_t row_size = eq::link::HS_SIZE;
constexpr uint32_t row_bytes = row_size / cell;
constexpr uint32_t check_offset = (row_bytes - 1) * cell;
constexpr uint32_t rom_row_size = row_bytes * 8;

void write_byte(gsp_t *c, uint32_t address, uint32_t value)
{
    wr_word(c, eq::sys::CMOSWE, value);
    gsp_wr(c, address, 8, value);
}

uint32_t checksum(gsp_t *c, uint32_t row)
{
    unsigned sum = 0;
    for (unsigned offset = 0; offset < check_offset; offset += cell)
        sum += gsp_rd(c, row + offset, 8);
    return ~sum & 255;
}

bool valid_row(gsp_t *c, uint32_t row)
{
    if (checksum(c, row) != gsp_rd(c, row + check_offset, 8)) return false;
    for (unsigned i = 0; i < 4; ++i) {
        const auto pair = gsp_rd(c, row + i * cell, 8);
        if ((pair >> 4) > 9 || (pair & 15) > 9) return false;
    }
    for (unsigned offset = 4 * cell; offset < check_offset; offset += cell) {
        const auto ch = gsp_rd(c, row + offset, 8);
        if ((ch < 'A' || ch > 'Z') && ch != ' ' && ch != '.' && ch != '!' && ch != '%' && ch != '?') return false;
    }
    return true;
}

void copy_factory_row(gsp_t *c, uint32_t dest, uint32_t source)
{
    for (unsigned i = 0; i < row_bytes; ++i)
        write_byte(c, dest + i * cell, gsp_sext(gsp_rd(c, source + i * 8, 8), 8));
}

void replace_row(gsp_t *c, uint32_t row, uint32_t bottom, uint32_t factory_bottom)
{
    for (auto dest = row; dest < bottom; dest += cell)
        write_byte(c, dest, gsp_rd(c, dest + row_size, 8));
    copy_factory_row(c, bottom, factory_bottom);
    write_byte(c, bottom + check_offset, checksum(c, bottom));
}

void reset_score_audits(gsp_t *c, uint32_t bad_audit)
{
    wr_word(c, bad_audit, 0);
    for (auto id : {eq::audit::AUD_WINSTREAK, eq::audit::AUD_PINSPEED, eq::audit::AUD_BEATEN, eq::audit::AUD_TAG}) {
        const auto record = eq::sys::CMOS + id * 6 * cell;
        for (unsigned i = 0; i < 4; ++i) write_byte(c, record + i * cell, 0);
        write_byte(c, record + 4 * cell, 255);
        write_byte(c, record + 5 * cell, 0xffff);
    }
}
}

uint32_t store_score_checksum(gsp_t *c, uint32_t row)
{
    const auto value = checksum(c, row);
    write_byte(c, row + check_offset, value);
    return value;
}

void validate_score_table(gsp_t *c, uint32_t descriptor, uint32_t bad_audit)
{
    // ROM_PTRS and the HSTD descriptor use bit addresses.
    const auto base = rd_long(c, descriptor);
    const auto last = rd_word(c, descriptor + 0x20);
    const auto factory = rd_long(c, descriptor + 0x50);
    const auto limit = rd_word(c, descriptor + 0x70);
    c->r[A8] = descriptor;
    c->r[A9] = base;
    c->r[A10] = last;
    for (unsigned pass = 0; pass < 2; ++pass) {
        c->r[A2] = pass;
        unsigned errors = 0;
        unsigned index = 1;
        while (index <= last) {
            const auto row = base + index * row_size;
            if (valid_row(c, row)) {
                ++index;
                continue;
            }
            replace_row(c, row, base + last * row_size, factory + last * rom_row_size);
            if (++errors >= limit) break;
        }
        if (index > last) {
            gsp_sub(c, index, last, 0);
            c->c = 0;
            return;
        }
        if (pass) {
            set_result_flags(c, pass);
            c->c = 1;
            return;
        }
        for (unsigned i = 0; i <= last; ++i)
            copy_factory_row(c, base + i * row_size, factory + i * rom_row_size);
        for (unsigned i = last + 1; i > 0; --i) {
            const auto row = base + (i - 1) * row_size;
            write_byte(c, row + check_offset, checksum(c, row));
        }
        reset_score_audits(c, bad_audit);
    }
}
}

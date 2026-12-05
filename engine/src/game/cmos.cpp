// HSTD.ASM stores each CMOS byte in the low half of a 16-bit word, most significant byte first.
#include "game/cmos.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
constexpr auto stride = eq::link::C_BYTE_SIZE;
native::Probe read("CMOS: read value"), write("CMOS: write value"), next("CMOS: advance pointer");

template<CmosSize Size, bool Write, bool Advance>
int access_value(gsp_t *c)
{
    if constexpr (Write) write_cmos(c, Size, Advance);
    else read_cmos(c, Size, Advance);
    return returns(c);
}
}

uint32_t read_cmos_value(gsp_t *c, uint32_t address, CmosSize size)
{
    native::hit(read);
    uint32_t value = 0;
    for (unsigned n = 0; n < static_cast<unsigned>(size); ++n)
        value = (value << 8) | read_raw(c, address + n * stride, 8);
    return value;
}

void read_cmos(gsp_t *c, CmosSize size, bool advance)
{
    const auto count = static_cast<unsigned>(size), base = c->r[A7];
    const auto value = read_cmos_value(c, base, size);
    c->r[A0] = value;
    if (advance) {
        native::hit(next);
        c->r[A7] = gsp_add(c, base, count * stride, 0);
        set_result_flags(c, value);
    } else {
        // MOVB sets N from the last byte; unsigned shifts and OR preserve that sign.
        c->n = (value & 0x80u) != 0;
        c->c = c->v = 0;
        c->z = value == 0;
    }
}

uint32_t audit_checksum(uint32_t value)
{
    return ~((value >> 24) + ((value >> 16) & 255) + ((value >> 8) & 255) + (value & 255)) & 0xffffu;
}

uint32_t read_game_counter(gsp_t *c, unsigned id, uint32_t bad_audit)
{
    const auto base = eq::sys::CMOS + id * 6 * stride;
    const auto saved_a0 = c->r[A0], saved_a7 = c->r[A7];
    c->r[A7] = base;
    read_cmos(c, CmosSize::long_word, true);
    const auto value = c->r[A0];
    read_cmos(c, CmosSize::word);
    if (c->r[A0] != audit_checksum(value)) wr_word(c, bad_audit, 1);
    c->r[A7] = saved_a7;
    c->r[A0] = saved_a0;
    c->c = 0;
    set_result_flags(c, value);
    return value;
}

void write_cmos_value(gsp_t *c, uint32_t address, uint32_t value, CmosSize size)
{
    native::hit(write);
    const auto count = static_cast<unsigned>(size);
    for (unsigned n = 0; n < count; ++n) {
        const auto part = value >> (8 * (count - 1 - n));
        store_field(c, eq::sys::CMOSWE, 0, part);
        write_raw(c, address + n * stride, 8, part);
    }
}

void write_cmos(gsp_t *c, CmosSize size, bool advance)
{
    const auto count = static_cast<unsigned>(size), base = c->r[A7], value = c->r[A0];
    write_cmos_value(c, base, value, size);
    if (advance) {
        native::hit(next);
        c->r[A7] = gsp_add(c, base, count * stride, 0);
    } else if (count > 1) {
        // WC_WORD increments the cursor between its last two bytes, then loads the original A0 again.
        gsp_add(c, base + (count - 2) * stride, stride, 0);
        set_result_flags(c, value);
    }
}

void store_game_counter(gsp_t *c, unsigned id, uint32_t value, unsigned bad)
{
    const auto saved_a7 = c->r[A7];
    c->r[A7] = eq::sys::CMOS + id * 6 * stride;
    c->r[A0] = value;
    write_cmos(c, CmosSize::long_word, true);
    c->r[A0] = audit_checksum(value) ^ bad;
    write_cmos(c, CmosSize::word);
    c->r[A0] = id;
    c->r[A7] = saved_a7;
}

void add_game_counter(gsp_t *c, unsigned id, uint32_t amount, uint32_t bad_audit)
{
    wr_word(c, bad_audit, 0);
    const auto value = read_game_counter(c, id, bad_audit);
    store_game_counter(c, id, value + amount, rd_word(c, bad_audit));
}

void increment_game_counter(gsp_t *c, unsigned id, uint32_t bad_audit)
{
    add_game_counter(c, id, 1, bad_audit);
}

bool register_cmos_access(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {s("RC_BYTE"), access_value<CmosSize::byte,false,false>}, {s("RC_BYTEI"), access_value<CmosSize::byte,false,true>},
        {s("RC_WORD"), access_value<CmosSize::word,false,false>}, {s("RC_WORDI"), access_value<CmosSize::word,false,true>},
        {s("RC_LONG"), access_value<CmosSize::long_word,false,false>}, {s("RC_LONGI"), access_value<CmosSize::long_word,false,true>},
        {s("WC_BYTE"), access_value<CmosSize::byte,true,false>}, {s("WC_BYTEI"), access_value<CmosSize::byte,true,true>},
        {s("WC_WORD"), access_value<CmosSize::word,true,false>}, {s("WC_WORDI"), access_value<CmosSize::word,true,true>},
        {s("WC_LONG"), access_value<CmosSize::long_word,true,false>}, {s("WC_LONGI"), access_value<CmosSize::long_word,true,true>}
    };
    if (!error.empty()) return false;
    for (auto [address, routine] : entries) {
        if (!register_native(address, 1, routine, "CMOS access")) {
            error = "cannot register CMOS access";
            return false;
        }
    }
    return true;
}
}

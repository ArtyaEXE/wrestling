// HSTD.ASM stores each CMOS byte in the low half of a 16-bit word, most significant byte first.
#include "game/cmos.h"
#include "xlat/eq.h"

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

void read_cmos(gsp_t *c, CmosSize size, bool advance)
{
    native::hit(read);
    const auto count = static_cast<unsigned>(size), base = c->r[A7];
    uint32_t value = 0;
    for (unsigned n = 0; n < count; ++n)
        value = (value << 8) | gsp_rd(c, base + n * stride, 8);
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

void write_cmos(gsp_t *c, CmosSize size, bool advance)
{
    native::hit(write);
    const auto count = static_cast<unsigned>(size), base = c->r[A7], value = c->r[A0];
    for (unsigned n = 0; n < count; ++n) {
        const auto part = value >> (8 * (count - 1 - n));
        gsp_st(c, eq::sys::CMOSWE, 0, part);
        gsp_wr(c, base + n * stride, 8, part);
    }
    if (advance) {
        native::hit(next);
        c->r[A7] = gsp_add(c, base, count * stride, 0);
    } else if (count > 1) {
        // WC_WORD increments the cursor between its last two bytes, then loads the original A0 again.
        gsp_add(c, base + (count - 2) * stride, stride, 0);
        set_result_flags(c, value);
    }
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
        if (!gsp_native_register(address, 1, routine, "CMOS access")) {
            error = "cannot register CMOS access";
            return false;
        }
    }
    return true;
}
}

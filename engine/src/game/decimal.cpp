// ADJUST.ASM BINBCD and BCDBIN. Each four-bit field holds one decimal place.
#include "game/decimal.h"

namespace wwf::game {
namespace {
native::Probe saturated("BINBCD: eight digits exceeded"), non_decimal("BCDBIN: digit above nine");
}

uint32_t pack_decimal(uint32_t value)
{
    if (value > 99999999u) {
        native::hit(saturated);
        return 0x99999999u;
    }
    uint32_t packed = 0;
    for (unsigned shift = 0; value; shift += 4) {
        packed |= (value % 10) << shift;
        value /= 10;
    }
    return packed;
}

uint32_t unpack_decimal(uint32_t packed, unsigned factor_bits)
{
    uint32_t value = 0, factor = 1;
    const auto mask = factor_bits < 32 ? (1u << factor_bits) - 1 : UINT32_MAX;
    for (; packed; packed >>= 4) {
        const auto digit = packed & 15;
        if (digit > 9) native::hit(non_decimal);
        // MPYU extends the source from field 1 before multiplying.
        value += digit * (factor & mask);
        factor *= 10;
    }
    return value;
}
}

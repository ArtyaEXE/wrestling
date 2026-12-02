// ADJUST.ASM BINBCD and BCDBIN. Each four-bit field holds one decimal place.
#include "game/decimal.h"

namespace wwf::game {
namespace {
native::Probe saturated("BINBCD: eight digits exceeded"), non_decimal("BCDBIN: digit above nine");

void result(gsp_t *c, uint32_t value)
{
    c->r[A0] = value;
    GSP_NZ(c, value);
    c->v = 0;
}
}

bool pack_decimal(gsp_t *c)
{
    auto value = c->r[A0];
    uint32_t packed = 0;
    if (value > 99999999u) {
        native::hit(saturated);
        packed = 0x99999999u;
    } else {
        for (unsigned shift = 0; value; shift += 4) {
            packed |= (value % 10) << shift;
            value /= 10;
        }
    }
    c->c = 0;
    result(c, packed);
    return true;
}

bool unpack_decimal(gsp_t *c)
{
    uint32_t value = 0, factor = 1;
    for (auto packed = c->r[A0]; packed; packed >>= 4) {
        const auto digit = packed & 15;
        if (digit > 9) native::hit(non_decimal);
        // MPYU extends the source from field 1 before multiplying.
        value += digit * gsp_zext(factor, c->fs[1]);
        factor *= 10;
        c->c = 0;
    }
    result(c, value);
    return true;
}

bool register_decimal(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    const auto pack = s("BINBCD"), unpack = s("BCDBIN");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(pack,[](gsp_t *c){ pack_decimal(c); return returns(c); },"BINBCD") ||
        !gsp_native_register_entry(unpack,[](gsp_t *c){ unpack_decimal(c); return returns(c); },"BCDBIN")) {
        error = "cannot register decimal conversions";
        return false;
    }
    return true;
}
}

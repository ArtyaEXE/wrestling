#pragma once
#include <cstdint>

namespace wwf::game {

// Game data can supply a factor narrower than the full 32-bit accumulator.
constexpr uint64_t unsigned_product(uint32_t value, uint32_t factor, unsigned factor_bits)
{
    const auto mask = factor_bits >= 32 ? UINT32_MAX : (1u << factor_bits) - 1;
    return uint64_t(value) * (factor & mask);
}

struct IntegerQuotient {
    uint32_t value;
    bool overflow;
};

// A failed division leaves the dividend intact.
constexpr IntegerQuotient signed_quotient(uint32_t numerator, uint32_t denominator)
{
    const auto dividend = static_cast<int32_t>(numerator);
    const auto divisor = static_cast<int32_t>(denominator);
    if (!divisor || (dividend == INT32_MIN && divisor == -1)) return {numerator, true};
    return {static_cast<uint32_t>(dividend / divisor), false};
}

constexpr IntegerQuotient unsigned_quotient(uint32_t dividend, uint32_t divisor)
{
    return divisor ? IntegerQuotient{dividend / divisor, false} : IntegerQuotient{dividend, true};
}
}

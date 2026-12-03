#pragma once
#include "game/game.h"

namespace wwf::game {

// Game data can supply a factor narrower than the full 32-bit accumulator.
inline uint64_t unsigned_product(uint32_t value, uint32_t factor, unsigned factor_bits)
{
    return uint64_t(value) * gsp_zext(factor, factor_bits);
}

// A scaled random draw returns the high half. Saved game state also retains its low half.
inline void store_random_product(gsp_t *c, uint32_t value, uint32_t factor)
{
    const auto product = unsigned_product(value, factor, c->fs[1]);
    c->r[A0] = static_cast<uint32_t>(product >> 32);
    c->r[A1] = static_cast<uint32_t>(product);
    c->z = product == 0;
}

// A truncated nonzero product may have a zero low word. Legacy callers observe both.
inline uint32_t low_product(gsp_t *c, uint32_t value, uint32_t factor)
{
    const auto product = unsigned_product(value, factor, c->fs[1]);
    c->z = product == 0;
    return static_cast<uint32_t>(product);
}

// A failed division leaves the dividend and the last comparison intact.
// Signed quotients also set the negative flag. Unsigned quotients preserve it.
inline uint32_t signed_quotient(gsp_t *c, uint32_t numerator, uint32_t denominator)
{
    const auto dividend = static_cast<int32_t>(numerator);
    const auto divisor = static_cast<int32_t>(denominator);
    if (!divisor || (dividend == INT32_MIN && divisor == -1)) {
        c->v = 1;
        return static_cast<uint32_t>(dividend);
    }
    const auto quotient = dividend / divisor;
    c->v = 0;
    c->n = quotient < 0;
    c->z = quotient == 0;
    return static_cast<uint32_t>(quotient);
}

inline uint32_t unsigned_quotient(gsp_t *c, uint32_t dividend, uint32_t divisor)
{
    if (!divisor) {
        c->v = 1;
        return dividend;
    }
    const auto quotient = dividend / divisor;
    c->v = 0;
    c->z = quotient == 0;
    return quotient;
}
}

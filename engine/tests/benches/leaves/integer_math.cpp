#include "game/integer_math.h"
#include <cstdio>

namespace {
using namespace wwf::game;

bool same(const gsp_t &reference, const gsp_t &game)
{
    return reference.r[A0] == game.r[A0] && reference.r[A1] == game.r[A1] &&
           reference.n == game.n && reference.z == game.z &&
           reference.c == game.c && reference.v == game.v;
}

bool compare(uint32_t value, uint32_t factor, unsigned width, unsigned flags)
{
    gsp_t initial{};
    initial.fs[1] = static_cast<uint8_t>(width);
    initial.r[A0] = value;
    initial.r[A1] = factor;
    initial.n = flags & 1;
    initial.z = (flags >> 1) & 1;
    initial.v = (flags >> 2) & 1;
    initial.c = (flags >> 3) & 1;
    auto reference = initial, game = initial;
    gsp_mpyu(&reference, A1, A0);
    store_random_product(&game, value, factor);
    if (!same(reference, game)) return false;

    reference = game = initial;
    gsp_mpyu(&reference, A0, A1);
    game.r[A1] = low_product(&game, factor, value);
    if (!same(reference, game)) return false;

    reference = game = initial;
    gsp_divs(&reference, A0, A1);
    game.r[A1] = signed_quotient(&game, factor, value);
    if (!same(reference, game)) return false;

    reference = game = initial;
    gsp_divu(&reference, A0, A1);
    game.r[A1] = unsigned_quotient(&game, factor, value);
    return same(reference, game);
}
}

int check_integer_math()
{
    constexpr uint32_t values[] = {0, 1, 3, 0xff, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff};
    unsigned cases = 0;
    for (auto value : values) for (auto factor : values) {
        for (unsigned width : {1u, 8u, 16u, 31u, 32u}) for (unsigned flags = 0; flags < 16; ++flags) {
            if (!compare(value, factor, width, flags)) {
                std::fprintf(stderr, "integer math: %08x, %08x, width %u, flags %u\n", value, factor, width, flags);
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u arithmetic cases matched both products, both quotients and condition flags\n", cases);
    return 0;
}

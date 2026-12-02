// PROGRESS.ASM distinguishes the last ladder match from its world-title eight-on-one variant.
#include "game/ladder_match.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
uint32_t belt, current, last;
native::Probe final_battle("is_final_match: last ladder slot"), intercontinental("is_8_on_1: intercontinental belt");
}

void bind_ladder_match(const Symbols &s)
{
    belt = s("belt_type");
    current = s("CURRENT_LADDER");
    last = s("LADDER") + (eq::progress_asm::FINAL_BATTLE - 1) * 32;
}

bool final_ladder_match(gsp_t *c)
{
    c->r[A14] = gsp_ld(c, current, 1);
    gsp_sub(c, c->r[A14], last, 0);
    c->c = c->z;
    if (c->c) native::hit(final_battle);
    return c->c != 0;
}

bool eight_on_one(gsp_t *c)
{
    c->r[A14] = rd_word(c, belt);
    if (c->r[A14]) return final_ladder_match(c);
    native::hit(intercontinental);
    GSP_NZ(c, c->r[A14]);
    c->v = c->c = 0;
    return false;
}

bool register_ladder_match(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_ladder_match(s);
    const auto final = s("is_final_match"), eight = s("is_8_on_1");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(final, [](gsp_t *c) { final_ladder_match(c); return returns(c); }, "is_final_match") ||
        !gsp_native_register_entry(eight, [](gsp_t *c) { eight_on_one(c); return returns(c); }, "is_8_on_1")) {
        error = "cannot register ladder match queries";
        return false;
    }
    return true;
}
}

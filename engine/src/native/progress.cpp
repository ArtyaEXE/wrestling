// PROGRESS.ASM (Jake Simpson): the ladder of battles, lineups, match types.
#include "native/native.h"

namespace wwf::native {

namespace {

constexpr int FINAL_BATTLE = 7;           // PROGRESS.ASM: the 8-on-1 battle is the last of the ladder
constexpr uint32_t LADDER_ENTRY = 0x20;   // bits per LADDER entry

// is_8_on_1's blocks (gen/c/gsp_PROGRESS.c), checked against the symbol table at registration.
constexpr uint32_t IS8_ENTRY = 0xFF9B3120u;      // 2: move @belt_type,a14 / jrz #no
constexpr uint32_t IS8_LADDER = 0xFF9B3160u;     // 3: move @CURRENT_LADDER,a14,L / cmpi / jrne #no
constexpr uint32_t IS8_YES = 0xFF9B31D0u;        // 2: setc / rets
constexpr uint32_t IS8_NO = 0xFF9B31F0u;         // 2: clrc / rets

uint32_t belt_type, current_ladder, final_battle_entry;

// The 8-on-1 final is on when a belt other than the intercontinental one is played and the ladder is at its last
// battle. The first block is already charged. Returns the carry, or -1 when stopped at a block (pc set).
int is_8_on_1_rest(gsp_t *c)
{
    c->r[14] = mov_ld(c, belt_type, 0);              // move @belt_type,a14
    if (!c->z) {
        if (!enter(c, IS8_LADDER, 3)) return -1;
        c->r[14] = mov_ld(c, current_ladder, 1);      // move @CURRENT_LADDER,a14,L
        gsp_sub(c, c->r[14], final_battle_entry, 0);  // cmpi LADDER+((FINAL_BATTLE-1)*20h),a14
        if (c->z) {
            if (!enter(c, IS8_YES, 2)) return -1;
            c->c = 1;
            return 1;
        }
    }
    if (!enter(c, IS8_NO, 2)) return -1;              // #no: not an 8-on-1 (or the intercontinental belt table)
    c->c = 0;
    return 0;
}

int is_8_on_1(gsp_t *c)
{
    charge(c, 2);
    if (is_8_on_1_rest(c) < 0) return 1;
    c->pc = gsp_pop(c);                               // rets
    return 1;
}

}  // namespace

int call_is_8_on_1(gsp_t *c, uint32_t return_addr)
{
    gsp_push(c, return_addr);                         // calla is_8_on_1
    if (!enter(c, IS8_ENTRY, 2)) return -1;
    const int carry = is_8_on_1_rest(c);
    if (carry < 0) return -1;
    gsp_pop(c);                                       // its rets lands on return_addr
    return carry;
}

bool register_progress(const SymbolLookup &sym, std::string &error)
{
    belt_type = need(sym, "belt_type", error);
    current_ladder = need(sym, "CURRENT_LADDER", error);
    const uint32_t ladder = need(sym, "LADDER", error);
    const uint32_t entry = need(sym, "is_8_on_1", error);
    if (!error.empty()) return false;
    if (entry != IS8_ENTRY) {
        error = "is_8_on_1 is not where the native code expects it: the source differs";
        return false;
    }
    final_battle_entry = ladder + (FINAL_BATTLE - 1) * LADDER_ENTRY;
    if (!gsp_native_register(entry, 1, is_8_on_1, "is_8_on_1")) {
        error = "cannot register native is_8_on_1";
        return false;
    }
    return true;
}

}  // namespace wwf::native

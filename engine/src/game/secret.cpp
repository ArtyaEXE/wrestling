// The secret moves (WRESTLE.ASM check_secret_moves), rewritten in C++.
//
// A11 points to the fighter's held-button condition followed by a zero-terminated list of input sequences.
// A set carry from the condition skips the sequence scan for this tick. Nothing
// while immobilized, dizzy, waiting for an animation or getting up. On a tick his switches changed, each table is
// matched against the player's recent switch history (wrest_joystat: 8 entries of time:switches, newest first): a
// table's first entry must be in the newest; each step skips history entries its mask hides; all steps found within
// the table's time limit - its move (`jump a0`: its RETS returns from check_secret_moves).
//
// The registers are the original's: it works in a7-a11 (a8-a11 are the wrestler process's locals).
#include "game/fighter_motion.h"
#include <string>

#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;

struct Addr {
    uint32_t wrest_joystat, round_tickcount, entry;
} A;

using native::Probe;
using native::hit;
Probe p_tick("secret (C++): check_secret_moves"), p_cond_no("secret (C++): the condition says no"),
    p_changed("secret (C++): switches changed this tick"), p_table("secret (C++): a table's first step"),
    p_match("secret (C++): all steps found"), p_zombie("secret (C++): a zombie: none"),
    p_slow("secret (C++): too slow"), p_move("secret (C++): the move");

uint32_t load(gsp_t *c, uint32_t addr, int field = 0)
{
    const uint32_t v = load_field(c, addr, field);
    GSP_NZ(c, v);
    c->v = 0;
    return v;
}

// After the condition: the tables (false: the machine stopped).
bool tables(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A10] = gsp_add(c, gsp_sll(c, observe_fighter_word(c, r[A13], FighterWord::roster_slot), 9), A.wrest_joystat, 0);
    r[A0] = load(c, r[A10] + 0x10);  // when his switches last changed
    r[A1] = load(c, A.round_tickcount);
    if (gsp_sub(c, r[A1], r[A0], 0), r[A1] != r[A0]) return true;
    hit(p_changed);
    for (;;) {  // #next_table
        r[A2] = load(c, r[A11], 1);
        r[A11] += 32;
        if (!r[A2]) return true;
        r[A9] = r[A10];
        r[A3] = 8;
        r[A0] = load(c, r[A2]);
        r[A1] = load(c, r[A2] + 0x10);
        r[A14] = load(c, r[A9], 1) & 0xFFFF;
        r[A14] &= ~r[A1];
        c->z = r[A14] == 0;
        if (r[A14] == 0) continue;
        hit(p_table);
        for (;;) {  // #loop: the sequence's next step
            r[A0] = load(c, r[A2]);
            r[A2] += 16;
            if (r[A0] & 0x80000000u) {  // #match: all its steps found
                hit(p_match);
                r[A14] = load(c, r[A13] + P::STATUS_FLAGS);
                const bool zombie = ((r[A14] >> P::B_ZOMBIE) & 1) != 0;
                c->z = !zombie;
                if (zombie) {
                    hit(p_zombie);
                    return true;
                }
                r[A0] &= 0x7FFF;
                r[A1] = load(c, A.round_tickcount) & 0xFFFF;
                r[A1] = gsp_sub(c, r[A1], r[A7], 0);
                if (gsp_sub(c, r[A1], r[A0], 0), static_cast<int32_t>(r[A1]) > static_cast<int32_t>(r[A0])) {
                    hit(p_slow);
                    break;
                }
                hit(p_move);
                r[A0] = load(c, r[A2], 1);
                return run_move(c, r[A0]);
            }
            r[A1] = load(c, r[A2]);
            r[A2] += 16;
            do {  // #skip: the history entries the step's mask hides
                r[A7] = load(c, r[A9], 1);
                r[A9] += 32;
                r[A8] = r[A7];
                r[A7] = gsp_srl(c, r[A7], 16);
                r[A8] &= 0xFFFF;
                r[A8] &= ~r[A1];
                c->z = r[A8] == 0;
            } while (r[A8] == 0 && --r[A3] != 0);  // dsjeq
            if (gsp_sub(c, r[A8], r[A0], 0), r[A8] != r[A0]) break;  // #failed
        }
    }
}

}  // namespace

bool check_secret_moves(gsp_t *c)
{
    uint32_t *r = c->r;
    hit(p_tick);
    if ((r[A14] = load(c, r[A13] + P::IMMOBILIZE_TIME)) != 0) return true;
    r[A14] = observe_fighter_word(c, r[A13], FighterWord::mode);
    if (gsp_sub(c, r[A14], P::MODE_DIZZY, 0), r[A14] == P::MODE_DIZZY) return true;
    if (gsp_sub(c, r[A14], P::MODE_WAITANIM, 0), r[A14] == P::MODE_WAITANIM) return true;
    if ((r[A14] = observe_fighter_word(c, r[A13], FighterWord::getup_time)) != 0) return true;
    r[A0] = load(c, r[A11], 1);
    r[A11] += 32;
    bool answer = false;
    {
        const Frame frame(c);
        if (!run_move_answer(c, r[A0], answer)) return false;
    }
    if (answer) {
        hit(p_cond_no);
        return true;
    }
    return tables(c);
}

namespace {

int entry(gsp_t *c)
{
    check_secret_moves(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

void bind_secret_moves(const Symbols &s)
{
    A = {s("wrest_joystat"), s("round_tickcount"), s("check_secret_moves")};
}

bool register_secret(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_secret_moves(s);
    if (!error.empty()) return false;
    if (!register_native(A.entry, 1, entry, "check_secret_moves (C++)")) {
        error = "cannot register check_secret_moves (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game

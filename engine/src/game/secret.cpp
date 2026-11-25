// The secret moves (WRESTLE.ASM check_secret_moves), rewritten in C++.
//
// a11 = the wrestler's secret move list: a condition routine (`call a0`: its carry set - no secret move this tick;
// the wrestler module's own code, still the original's), then tables of joystick sequences, 0-terminated. Nothing
// while immobilized, dizzy, waiting for an animation or getting up. On a tick his switches changed, each table is
// matched against the player's recent switch history (wrest_joystat: 8 entries of time:switches, newest first): a
// table's first entry must be in the newest; each step skips history entries its mask hides; all steps found within
// the table's time limit - its move (`jump a0`: its RETS returns from check_secret_moves).
//
// The registers are the original's: it works in a7-a11 (a8-a11 are the wrestler process's locals).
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
    const uint32_t v = gsp_ld(c, addr, field);
    GSP_NZ(c, v);
    c->v = 0;
    return v;
}

// JRUC / JUMP into the original's code at our own level: its RETS ends us.
bool jump(gsp_t *c, uint32_t addr)
{
    const uint32_t kept = rd_long(c, c->r[SP]);
    const bool ok = call(c, addr, {}, 0);
    wr_long(c, c->r[SP], kept);
    return ok;
}

// After the condition: the tables (false: the machine stopped).
bool tables(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A10] = gsp_add(c, gsp_sll(c, load(c, r[A13] + P::PLYRNUM), 9), A.wrest_joystat, 0);
    r[A0] = load(c, r[A10] + 0x10);  // when his switches last changed
    r[A1] = load(c, A.round_tickcount);
    if (gsp_sub(c, r[A1], r[A0], 0), !c->z) return true;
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
        c->z = (r[A14] &= ~r[A1]) == 0;
        if (c->z) continue;
        hit(p_table);
        for (;;) {  // #loop: the sequence's next step
            r[A0] = load(c, r[A2]);
            r[A2] += 16;
            if (c->n) {  // #match: all its steps found
                hit(p_match);
                c->z = !(((r[A14] = load(c, r[A13] + P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1);
                if (!c->z) {
                    hit(p_zombie);
                    return true;
                }
                r[A0] &= 0x7FFF;
                r[A1] = load(c, A.round_tickcount) & 0xFFFF;
                r[A1] = gsp_sub(c, r[A1], r[A7], 0);
                if (gsp_sub(c, r[A1], r[A0], 0), !(c->n ^ c->v) && !c->z) {
                    hit(p_slow);
                    break;
                }
                hit(p_move);
                r[A0] = load(c, r[A2], 1);
                return jump(c, r[A0]);
            }
            r[A1] = load(c, r[A2]);
            r[A2] += 16;
            do {  // #skip: the history entries the step's mask hides
                r[A7] = load(c, r[A9], 1);
                r[A9] += 32;
                r[A8] = r[A7];
                r[A7] = gsp_srl(c, r[A7], 16);
                r[A8] &= 0xFFFF;
                c->z = (r[A8] &= ~r[A1]) == 0;
            } while (c->z && --r[A3] != 0);  // dsjeq
            if (gsp_sub(c, r[A8], r[A0], 0), !c->z) break;  // #failed
        }
    }
}

}  // namespace

bool check_secret_moves(gsp_t *c)
{
    uint32_t *r = c->r;
    hit(p_tick);
    if ((r[A14] = load(c, r[A13] + P::IMMOBILIZE_TIME)) != 0) return true;
    r[A14] = load(c, r[A13] + P::PLYRMODE);
    if (gsp_sub(c, r[A14], P::MODE_DIZZY, 0), c->z) return true;
    if (gsp_sub(c, r[A14], P::MODE_WAITANIM, 0), c->z) return true;
    if ((r[A14] = load(c, r[A13] + P::GETUP_TIME)) != 0) return true;
    r[A0] = load(c, r[A11], 1);
    r[A11] += 32;
    if (!call(c, r[A0])) return false;  // the wrestler's condition
    if (c->c) {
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

bool register_secret(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    A = {s("wrest_joystat"), s("round_tickcount"), s("check_secret_moves")};
    if (!error.empty()) return false;
    if (!gsp_native_register(A.entry, 1, entry, "check_secret_moves (C++)")) {
        error = "cannot register check_secret_moves (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game

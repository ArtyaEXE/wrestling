// Pins and the raised arm (WRESTLE2.ASM ck_teammate_pin, raisearm_check, can_pin), rewritten in C++. Each answers
// in the carry (the callers - mode_normal of every wrestler - test it) and returns that answer, so a C++ caller
// reads the result instead of the flag. The registers are the original's.
#include <string>
#include "game/mproc.h"
#include <tuple>

#include "game/game.h"
#include "game/fighter_motion.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;

struct Addr {
    uint32_t process_ptrs, royal_rumble, final_ptr;
} A;

using native::Probe;
using native::hit;
Probe p_teammate("pins (C++): ck_teammate_pin: a teammate has pinned"),
    p_ra_rumble("pins (C++): raisearm_check: rumble, the player, final not over"),
    p_ra_alive("pins (C++): raisearm_check: an opponent alive"),
    p_ra_zombie("pins (C++): raisearm_check: an opponent is a zombie"),
    p_ra_out("pins (C++): raisearm_check: I am outside: raise"),
    p_ra_in("pins (C++): raisearm_check: an opponent is inside"),
    p_ra_yes("pins (C++): raisearm_check: all down outside: raise"),
    p_cp_alive("pins (C++): can_pin: an opponent alive"), p_cp_far("pins (C++): can_pin: too far"),
    p_cp_notpinable("pins (C++): can_pin: not pinable"), p_cp_yes("pins (C++): can_pin: pin him");

uint32_t load(gsp_t *c, uint32_t addr, int field = 0)
{
    const uint32_t v = load_field(c, addr, field);
    GSP_NZ(c, v);
    c->v = 0;
    return v;
}

}  // namespace

// C set if a teammate (same side, not me) has pinned (B_DID_PIN). a2, a3 kept. The decisions are the plain
// comparisons the original made through the flags; the flag writes stay so the compatible callers see the same
// status the translated routine leaves.
bool ck_teammate_pin(gsp_t *c)
{
    uint32_t *r = c->r;
    const uint32_t a2 = r[A2], a3 = r[A3];
    r[A1] = A.process_ptrs;
    r[A2] = observe_fighter_word(c, r[A13], FighterWord::team);
    bool found = false;
    for (r[A0] = G::NUM_WRES; r[A0] != 0; r[A0]--) {
        r[A3] = observe_wrestler_at_slot(c, r[A1]);
        r[A1] += 32;
        if (!r[A3]) continue;
        gsp_sub(c, r[A13], r[A3], 0);
        if (r[A13] == r[A3]) continue;
        r[A14] = observe_fighter_word(c, r[A3], FighterWord::team);
        gsp_sub(c, r[A2], r[A14], 0);
        if (r[A2] != r[A14]) continue;
        r[A14] = load(c, r[A3] + P::STATUS_FLAGS);
        const bool pinned = ((r[A14] >> P::B_DID_PIN) & 1) != 0;
        c->z = !pinned;
        if (pinned) {
            hit(p_teammate);
            found = true;
            break;
        }
    }
    r[A2] = a2, r[A3] = a3;
    c->c = found;
    return found;
}

// C set (raise the arm) if every opponent is dead (none a zombie) and either I am outside or all of them are; never
// for a player in the rumble before the final is over.
bool raisearm_check(gsp_t *c)
{
    uint32_t *r = c->r;
    if ((r[A14] = load(c, A.royal_rumble)) != 0 && (r[A14] = observe_fighter_word(c, r[A13], FighterWord::control_type)) == 0) {
        r[A14] = load(c, load(c, A.final_ptr, 1));
        if ((r[A14] & 0x80000000u) == 0) {
            hit(p_ra_rumble);
            c->c = 0;
            return false;
        }
    }
    r[A0] = observe_fighter_word(c, r[A13], FighterWord::team);
    r[A2] = A.process_ptrs;
    r[A4] = 0;
    c->z = 1;
    for (r[A1] = G::NUM_WRES; r[A1] != 0; r[A1]--) {
        r[A3] = observe_wrestler_at_slot(c, r[A2]);
        r[A2] += 32;
        if (!r[A3]) continue;
        r[A14] = observe_fighter_word(c, r[A3], FighterWord::team);
        gsp_sub(c, r[A0], r[A14], 0);
        if (r[A0] == r[A14]) continue;
        r[A14] = observe_fighter_word(c, r[A3], FighterWord::mode);
        gsp_sub(c, r[A14], P::MODE_DEAD, 0);
        if (r[A14] != P::MODE_DEAD) {
            hit(p_ra_alive);
            c->c = 0;
            return false;
        }
        r[A14] = load(c, r[A3] + P::STATUS_FLAGS, 1);
        const bool zombie = ((r[A14] >> P::B_ZOMBIE) & 1) != 0;
        c->z = !zombie;
        if (zombie) {
            hit(p_ra_zombie);
            c->c = 0;
            return false;
        }
        if ((r[A3] = observe_fighter_word(c, r[A3], FighterWord::ring_level)) != 0) continue;
        r[A4] = gsp_add(c, r[A4], 1, 0);
    }
    if ((r[A14] = observe_fighter_word(c, r[A13], FighterWord::ring_level)) != 0) {
        hit(p_ra_out);
    } else {
        GSP_NZ(c, r[A4]);  // move a4,a4
        c->v = 0;
        if (r[A4] != 0) {
            hit(p_ra_in);
            c->c = 0;
            return false;
        }
        hit(p_ra_yes);
    }
    c->c = 1;
    return true;
}

// C set (pin) if every opponent is dead (none a zombie) and the closest is near and pinable: pin him. The
// decisions are plain comparisons and bit tests; the subtractions stay for the status the compatible callers see.
bool try_queue_pin(gsp_t *c, uint32_t fighter)
{
    uint32_t *r = c->r;
    r[A0] = A.process_ptrs;
    r[A3] = observe_fighter_word(c, fighter, FighterWord::team);
    for (r[A1] = G::NUM_WRES; r[A1] != 0; r[A1]--) {
        r[A2] = observe_wrestler_at_slot(c, r[A0]);
        r[A0] += 32;
        if (!r[A2]) continue;
        r[A14] = observe_fighter_word(c, r[A2], FighterWord::team);
        gsp_sub(c, r[A3], r[A14], 0);
        if (r[A3] == r[A14]) continue;
        r[A14] = observe_fighter_word(c, r[A2], FighterWord::mode);
        gsp_sub(c, r[A14], P::MODE_DEAD, 0);
        if (r[A14] != P::MODE_DEAD) {
            hit(p_cp_alive);
            c->c = 0;
            return false;
        }
        r[A14] = load(c, r[A2] + P::STATUS_FLAGS);
        const bool zombie = ((r[A14] >> P::B_ZOMBIE) & 1) != 0;
        c->z = !zombie;
        if (zombie) {
            c->c = 0;
            return false;
        }
    }
    r[A0] = fighter_target(c, fighter, TargetField::distance);
    gsp_sub(c, r[A0], 0x70, 0);
    if (static_cast<int32_t>(r[A0]) > 0x70) {
        hit(p_cp_far);
        c->c = 0;
        return false;
    }
    r[A0] = fighter_target(c, fighter, TargetField::z);
    gsp_sub(c, r[A0], 0x50, 0);
    if (static_cast<int32_t>(r[A0]) > 0x50) {
        hit(p_cp_far);
        c->c = 0;
        return false;
    }
    const auto opponent = r[A0] = opponent_process(c, fighter);
    r[A14] = load(c, opponent + P::STATUS_FLAGS);
    const bool pinable = ((r[A14] >> P::B_PINABLE) & 1) != 0;
    c->z = !pinable;
    if (!pinable) {
        hit(p_cp_notpinable);
        c->c = 0;
        return false;
    }
    hit(p_cp_yes);
    r[A14] = load(c, opponent + P::STATUS_FLAGS) | P::M_PINNED;
    store_field(c, opponent + P::STATUS_FLAGS, 0, r[A14]);
    store_field(c, opponent + P::WHOPINNEDME, 1, fighter);
    r[A14] = 0;
    for (uint32_t f : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL}) store_field(c, opponent + f, 1, 0);
    set_process_ticks(c, opponent, r[A14] = 1, c->fs[0]);  // the pinned one wakes next tick
    r[A14] = load(c, opponent + P::STATUS_FLAGS) & ~P::M_KOD;
    c->z = r[A14] == 0;
    store_field(c, opponent + P::STATUS_FLAGS, 0, r[A14]);
    c->c = 1;
    return true;
}

bool can_pin(gsp_t *c) { return try_queue_pin(c, c->r[A13]); }

namespace {

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

void bind_pins(const Symbols &s)
{
    A = {s("process_ptrs"), s("royal_rumble"), s("FINAL_PTR")};
}

bool register_pins(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_pins(s);
    if (!error.empty()) return false;
    for (const auto &[name, fn] : {std::tuple{"ck_teammate_pin", &entry<ck_teammate_pin>},
                                   std::tuple{"raisearm_check", &entry<raisearm_check>},
                                   std::tuple{"can_pin", &entry<can_pin>}}) {
        const uint32_t addr = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name + " (C++)";
            return false;
        }
    }
    return true;
}

}  // namespace wwf::game

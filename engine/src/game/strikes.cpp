// The wrestlers' moves read from the source as data (tools/xlat/xmoves.py -> xlat/moves.inc), run in C++.
//
// The button handlers of the wrestler modules (#punch, #super_kick, ... of every mode) are JJXM chains: by the
// opponent's mode, and how far he is in x and z, a move. The moves differ from wrestler to wrestler in their order
// and their tests, not in what they are made of: the source's macros - an animation (FACE24: the "2" or the "4" one
// by facing up or not; change_anim1a or change_anim1), the wrestler's sounds (WRSND), SETMODE - calls, conditional
// jumps, and the plain register work of the tests (a field loaded, compared, a bit tested, masked). So a move is a
// list of such steps here, read from the source with the values the assembler gives; a target the reader does not
// take (any other code) is still the original's, called as it would be jumped to: at the same level.
//
// The eight secret-move tables supply the held-button conditions and actions. The game enters these through
// the tables. Their internal branches and local calls share the move interpreter and its register state.
#include "game/award_icons.h"
#include "game/holds.h"
#include "game/held_controls.h"
#include "game/announcer_queue.h"
#include "game/sound_effects.h"
#include <string>
#include <unordered_map>

#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;

struct JEntry {
    uint32_t mode;
    bool jump;  // JJXM MODE,target: always `less`
    uint32_t dx, dz, less, more;
};
struct Chain {
    uint32_t addr;
    int w;
    int first, n;
    uint32_t end;  // JJXM_END (LOCKUP): no entry for his mode
};
enum Op : uint8_t {
    RETS, JUMP, JCC, CALL, ANIM, SOUND, SETMODE, LD, ST, LDABS, STABS, CLR, MOVI, MOVK, MOVR, CMPI, CMP, ADDI, SUB,
    AND, ANDI, ORI, BTSTK, BTSTR, SLL, SRL, SRA, ABS, NEG, INC, DEC, ANDNI, XORI, OR, PUSHM, PULLM, CLRC, SETC, PUSH1,
    PULL1, SLLR, SRLR, SRAR, CALLR, SUBI, LMO, RL, RLR, SLA
};
// r: the register (rd), s: the second (rs, or a load's / store's base), fld: the field (1: long) or ANIM's 1a;
// a, b: the values (JUMP / JCC / CALL: the target, r = JCC's condition; ANIM: the "2" and the "4" animation (0: no
// FACE24); SOUND: MASTER_SOUND_TABLE's and DEFAULT_SOUND_TABLE's entry; LD / ST: the displacement).
struct Step {
    Op k;
    uint8_t r, s, fld;
    uint32_t a, b;
};
struct Prog {
    uint32_t addr;
    int w;
    int first, n;
    bool external_entry;
};

#include "xlat/moves.inc"

struct Addr {
    uint32_t get_opp_plyrmode, round_award, hold_reversal, opponent, punch, power_punch, power_kick, ignore, endless;
    uint32_t walk, climb, bounce, woosh, teammate_pin, raise_arm, pin;
} A;

std::unordered_map<uint32_t, const Chain *> chains;
std::unordered_map<uint32_t, const Prog *> progs;

using native::Probe;
using native::hit;
Probe p_chain("strikes (C++): a JJXM chain"), p_near("strikes (C++): chain: near move"),
    p_far("strikes (C++): chain: far move"), p_single("strikes (C++): chain: one move for the mode"),
    p_lockup("strikes (C++): chain: no entry for his mode (LOCKUP)"), p_prog("strikes (C++): a move"),
    p_face4("strikes (C++): move: facing down (4 anim)"), p_plain("strikes (C++): move: animation without FACE24"),
    p_anim1("strikes (C++): move: change_anim1 (not 1a)"), p_rets("strikes (C++): move: RETS alone"),
    p_snd_default("strikes (C++): WRSND: the default sound"), p_snd_none("strikes (C++): WRSND: no sound"),
    p_setmode("strikes (C++): move: SETMODE"), p_jcc("strikes (C++): move: a test jumps"),
    p_call("strikes (C++): move: calls a routine"), p_jump("strikes (C++): move: jumps away"),
    p_other("strikes (C++): other code (original)");

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

// The TMS34010's jump conditions (xisa.CONDS).
bool cond(const gsp_t *c, uint8_t cc)
{
    switch (cc) {
    case 0: return true;
    case 1: return !c->n && !c->z;
    case 2: return c->c || c->z;
    case 3: return !c->c && !c->z;
    case 4: return c->n ^ c->v;
    case 5: return !(c->n ^ c->v);
    case 6: return (c->n ^ c->v) || c->z;
    case 7: return !(c->n ^ c->v) && !c->z;
    case 8: return c->c;
    case 9: return !c->c;
    case 10: return c->z;
    case 11: return !c->z;
    case 12: return c->v;
    case 13: return !c->v;
    case 14: return c->n;
    default: return !c->n;
    }
}

uint32_t disp(const Step &s) { return static_cast<uint32_t>(static_cast<int16_t>(s.a)); }
void nz(gsp_t *c, uint32_t v)
{
    GSP_NZ(c, v);
    c->v = 0;
}

bool call_move_routine(gsp_t *c, uint32_t address)
{
    if (address == A.woosh) return call_cpp<play_block_woosh>(c);
    if (address == A.walk) return call_cpp<execute_walk>(c);
    if (address == A.climb) return call_cpp<climb_turnbuckle>(c);
    if (address == A.bounce) return call_cpp<bounce_off_ropes>(c);
    if (address == A.round_award) return call_cpp<add_round_icons>(c);
    if (address == A.hold_reversal) return call_cpp<check_hold_reversal>(c);
    if (address == A.endless) return call_cpp<stop_endless_sound>(c);
    if (progs.find(address) != progs.end() || chains.find(address) != chains.end()) {
        const Frame frame(c);
        return run_move(c,address);
    }
    void (*routine)(gsp_t *) = nullptr;
    if (address == A.get_opp_plyrmode) routine = get_opp_plyrmode;
    else if (address == A.opponent) routine = get_opp_process;
    else if (address == A.punch) routine = get_punch_dtime;
    else if (address == A.power_punch) routine = get_powerp_dtime;
    else if (address == A.power_kick) routine = get_powerk_dtime;
    else if (address == A.ignore) routine = ck_ignore;
    else if (address == A.teammate_pin) routine = ck_teammate_pin;
    else if (address == A.raise_arm) routine = raisearm_check;
    else if (address == A.pin) routine = can_pin;
    if (!routine) return call(c,address);
    const Frame frame(c);
    routine(c);
    return !c->stop;
}

enum class End { Rets, Jump, Stopped };

// The move's steps from `p`; on Jump, `addr` is where it goes.
End run_prog(gsp_t *c, const Prog &p, uint32_t &addr)
{
    hit(p_prog);
    uint32_t *r = c->r;
    for (const Step *s = kSteps + p.first, *end = s + p.n; s != end; s++) {
        switch (s->k) {
        case RETS:
            if (s == kSteps + p.first) hit(p_rets);
            return End::Rets;
        case JUMP:
            hit(p_jump);
            addr = s->a;
            return End::Jump;
        case JCC:
            if (cond(c, s->r)) {
                hit(p_jcc);
                addr = s->a;
                return End::Jump;
            }
            break;
        case CALL:
            hit(p_call);
            if (!call_move_routine(c,s->a)) return End::Stopped;
            break;
        case ANIM: {
            if (s->b) {  // FACE24
                r[A14] = rd_word(c, r[A13] + P::FACING_DIR);
                r[A0] = s->a;
                c->z = !((r[A14] >> G::MOVE_UP_BIT) & 1);
                if (c->z) {
                    hit(p_face4);
                    r[A0] = s->b;
                }
            } else {
                hit(p_plain);
                r[A0] = s->a;
                nz(c, r[A0]);
            }
            const Frame f(c);
            if (!s->fld) hit(p_anim1);
            if (!(s->fld ? change_anim1a(c) : change_anim1(c))) return End::Stopped;
            break;
        }
        case SOUND:  // WRSND
            r[A0] = gsp_ld(c, s->a, 0);
            nz(c, r[A0]);
            if (c->n) {
                hit(p_snd_default);
                r[A0] = gsp_ld(c, s->b, 0);
                nz(c, r[A0]);
                if (c->z) {
                    hit(p_snd_none);
                    break;
                }
            }
            if (!call_cpp<play_table_sound>(c)) return End::Stopped;
            break;
        case SETMODE:  // a0 kept (PUSH / PULL)
            hit(p_setmode);
            if (rd_word(c, r[A13] + P::PLYRMODE) != P::MODE_DEAD) wr_word(c, r[A13] + P::PLYRMODE, s->a);
            nz(c, r[A0]);
            break;
        case LD: nz(c, r[s->r] = gsp_ld(c, r[s->s] + disp(*s), s->fld)); break;
        case ST: gsp_st(c, r[s->s] + disp(*s), s->fld, r[s->r]); break;
        case LDABS: nz(c, r[s->r] = gsp_ld(c, s->a, s->fld)); break;
        case STABS: gsp_st(c, s->a, s->fld, r[s->r]); break;
        case CLR:
            r[s->r] = 0;
            c->z = 1;
            break;
        case MOVI: nz(c, r[s->r] = s->a); break;
        case MOVK: r[s->r] = s->a; break;
        case MOVR: nz(c, r[s->r] = r[s->s]); break;
        case CMPI: gsp_sub(c, r[s->r], s->a, 0); break;
        case CMP: gsp_sub(c, r[s->r], r[s->s], 0); break;
        case ADDI: r[s->r] = gsp_add(c, r[s->r], s->a, 0); break;
        case SUB: r[s->r] = gsp_sub(c, r[s->r], r[s->s], 0); break;
        case AND: c->z = (r[s->r] &= r[s->s]) == 0; break;
        case ANDI: c->z = (r[s->r] &= s->a) == 0; break;
        case ORI: c->z = (r[s->r] |= s->a) == 0; break;
        case BTSTK: c->z = !((r[s->r] >> (s->a & 31)) & 1); break;
        case BTSTR: c->z = !((r[s->r] >> (r[s->s] & 31)) & 1); break;
        case SLL: r[s->r] = gsp_sll(c, r[s->r], s->a & 31); break;
        case SRL: r[s->r] = gsp_srl(c, r[s->r], s->a & 31); break;
        case SRA: r[s->r] = gsp_sra(c, r[s->r], s->a & 31); break;
        case ABS: {
            const uint32_t t = r[s->r];
            c->n = static_cast<uint8_t>(t >> 31);
            r[s->r] = (t >> 31) ? 0u - t : t;
            c->z = r[s->r] == 0;
            c->v = t == 0x80000000u;
            break;
        }
        case NEG: r[s->r] = gsp_sub(c, 0, r[s->r], 0); break;
        case INC: r[s->r] = gsp_add(c, r[s->r], 1, 0); break;
        case DEC: r[s->r] = gsp_sub(c, r[s->r], 1, 0); break;
        case ANDNI: c->z = (r[s->r] &= ~s->a) == 0; break;
        case XORI: c->z = (r[s->r] ^= s->a) == 0; break;
        case OR: c->z = (r[s->r] |= r[s->s]) == 0; break;
        case PUSHM:  // MMTM SP (PUSH of three or more): a = the registers' mask
            for (int x = 0; x <= A14; x++)
                if ((s->a >> x) & 1) {
                    r[SP] -= 32;
                    wr_long(c, r[SP], r[x]);
                }
            break;
        case PULLM:
            for (int x = A14; x >= 0; x--)
                if ((s->a >> x) & 1) {
                    r[x] = rd_long(c, r[SP]);
                    r[SP] += 32;
                }
            break;
        case PUSH1:
            r[SP] -= 32;
            wr_long(c, r[SP], r[s->r]);
            break;
        case PULL1:
            nz(c, r[s->r] = rd_long(c, r[SP]));
            r[SP] += 32;
            break;
        case SLLR: r[s->r] = gsp_sll(c, r[s->r], r[s->s] & 31); break;
        case SRLR: r[s->r] = gsp_srl(c, r[s->r], (0u - r[s->s]) & 31); break;  // SRL / SRA Rs: by -Rs
        case SRAR: r[s->r] = gsp_sra(c, r[s->r], (0u - r[s->s]) & 31); break;
        case SUBI: r[s->r] = gsp_sub(c, r[s->r], s->a, 0); break;
        case RL: r[s->r] = gsp_rl(c, r[s->r], s->a & 31); break;
        case RLR: r[s->r] = gsp_rl(c, r[s->r], r[s->s] & 31); break;
        case SLA: r[s->r] = gsp_sla(c, r[s->r], s->a & 31); break;
        case LMO: {  // the leftmost 1 of rs: 31 - its bit (0 and Z for none)
            const uint32_t t = r[s->s];
            if (t) {
                int q = 31;
                while (!(t >> q)) q--;
                r[s->r] = 31u - static_cast<uint32_t>(q);
                c->z = 0;
            } else {
                r[s->r] = 0;
                c->z = 1;
            }
            break;
        }
        case CALLR:  // call aN
            hit(p_call);
            if (!call_move_routine(c,r[s->r])) return End::Stopped;
            break;
        case CLRC: c->c = 0; break;
        case SETC: c->c = 1; break;
        }
    }
    return End::Rets;  // (the reader ends every move with a RETS or a jump)
}

}  // namespace

// The routine at `addr` (a chain, a move, or the original's code), entered as the original enters it: its return
// address in place, the C++ at its level. False if the machine stopped.
bool run_move(gsp_t *c, uint32_t addr)
{
    for (;;) {
        if (const auto ch = chains.find(addr); ch != chains.end()) {
            hit(p_chain);
            const Chain &k = *ch->second;
            { const Frame frame(c); get_opp_plyrmode(c); }  // JJXM_INIT
            c->r[A1] = rd_word(c, c->r[A13] + P::CLOSEST_XDIST);
            c->r[A2] = rd_word(c, c->r[A13] + P::CLOSEST_ZDIST);
            const JEntry *e = kJEntries + k.first, *end = e + k.n;
            for (; e != end; e++) {
                gsp_sub(c, c->r[A0], e->mode, 0);  // cmpi MODE_x,a0 / jrne
                if (c->z) break;
            }
            if (e == end) {
                hit(p_lockup);
                return jump(c, k.end);
            }
            if (e->jump) {
                hit(p_single);
                addr = e->less;
                continue;
            }
            gsp_sub(c, c->r[A1], e->dx, 0);
            if (cond(c, 7)) {  // jrgt more
                hit(p_far);
                addr = e->more;
                continue;
            }
            gsp_sub(c, c->r[A2], e->dz, 0);
            if (cond(c, 7)) {
                hit(p_far);
                addr = e->more;
                continue;
            }
            hit(p_near);
            addr = e->less;
            continue;
        }
        if (const auto p = progs.find(addr); p != progs.end()) {
            const End e = run_prog(c, *p->second, addr);
            if (e != End::Jump) return e == End::Rets;
            continue;
        }
        hit(p_other);
        return jump(c, addr);
    }
}

namespace {

int entry(gsp_t *c)
{
    run_move(c, c->pc);
    return c->stop ? 1 : returns(c);
}

}  // namespace

bool is_move_handler(uint32_t address)
{
    const auto *handler = gsp_native_find_entry(address);
    return handler && handler->fn == entry;
}

bool register_strikes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_walk(s);
    bind_pins(s);
    bind_turnbuckle(s);
    bind_sound_effects(s);
    bind_award_icons(s);
    bind_endless_sound(s);
    bind_input_durations(s);
    bind_process_ptrs(s);
    bind_input_direction(s);
    A = {s("get_opp_plyrmode"),s("round_award"),s("bozo_check"),s("get_opp_process"),
         s("get_punch_dtime"),s("get_powerp_dtime"),s("get_powerk_dtime"),s("ck_ignore"),s("FIND_AND_KILL_ENDLESS"),
         s("execute_walk"),s("climb_turnbuckle"),s("bounce_off_ropes"),s("BLOCK_WOOSH"),
         s("ck_teammate_pin"),s("raisearm_check"),s("can_pin")};
    if (!error.empty()) return false;
    for (const Chain &k : kChains) chains[k.addr] = &k;
    for (const Prog &p : kProgs) progs[p.addr] = &p;
    for (const auto &[addr, k] : chains)
        if (!gsp_native_register_entry(addr, entry, "a JJXM chain (C++)")) {
            error = "cannot register a JJXM chain";
            return false;
        }
    for (const auto &[addr, p] : progs)  // (a handler written in C++ by hand - moves.cpp - has its address already)
        if (p->external_entry && !gsp_native_find(addr) && !gsp_native_register_entry(addr, entry, "a wrestler's move (C++)")) {
            error = "cannot register a wrestler's move";
            return false;
        }
    return true;
}

}  // namespace wwf::game

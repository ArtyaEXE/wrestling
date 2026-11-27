// The opening of the secret move actions (what check_secret_moves jumps to when a joystick sequence matched), in
// all eight wrestler modules, from the table tools/secret_actions.py builds out of gen/c:
//   U  move *a13(ANIMODE),a0 / btst MODE_UNINT_BIT,a0 / jrnz #out (rets)
//      calla get_opp_plyrmode
//   K  cmpi MODE_x,a0 / jrz|jrnz T                                  (one or more)
//   then the rest (the move): the original, unless it is a plain rets.
// A branch to a plain rets returns natively; to anything else, the original goes on there. Entries: U and the
// return of get_opp_plyrmode (a resume after the call stopped).
#include "native/native.h"
#include "game/game.h"

#include <string>
#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A13 = 13 };

struct SaCmp {
    uint32_t blk, val;
    uint8_t eq;            // 1: jrz / jreq, 0: jrnz / jrne
    uint32_t target;
    uint8_t target_rets;   // the target is a plain rets
};
struct SecretAction {
    uint32_t u, animode, bit, out, call, ret;
    uint8_t ncmp;
    SaCmp cmp[8];
    uint32_t tail;
    uint8_t tail_rets;
    const char *name;
};
#include "native/secret_actions_tables.inc"
constexpr size_t N_SA = sizeof(secret_actions) / sizeof(secret_actions[0]);

constexpr uint32_t GET_OPP_PLYRMODE = 0xFF82EB10u;

Probe p_sa_unint("secret action: uninterruptible: out"), p_sa_no("secret action: opponent's mode: no (rets)"),
    p_sa_on("secret action: on to the move (original)");

// A plain rets block at `a`.
bool sa_rets(gsp_t *c, Blocks &blk, uint32_t a)
{
    LEAF_BLK(a, 1);
    leaf_rets(c);
    return true;
}

bool sa_at(gsp_t *c, Blocks &blk, const SecretAction &s, bool after_call)
{
    if (!after_call) {
        LEAF_BLK(s.u, 3);
        c->r[A0] = mov_ld(c, c->r[A13] + s.animode, 0);
        c->z = !((c->r[A0] >> s.bit) & 1);
        if (!c->z) {
            hit(p_sa_unint);
            return sa_rets(c, blk, s.out);
        }
        LEAF_BLK(s.call, 1);
        const game::Frame frame(c);
        game::get_opp_plyrmode(c);
    }
    for (int k = 0; k < s.ncmp; k++) {
        const SaCmp &m = s.cmp[k];
        LEAF_BLK(m.blk, 2);
        gsp_sub(c, c->r[A0], m.val, 0);
        if (c->z == (m.eq != 0)) {
            if (m.target_rets) {
                hit(p_sa_no);
                return sa_rets(c, blk, m.target);
            }
            hit(p_sa_on);
            continue_original(c, m.target);
            return false;
        }
    }
    if (s.tail_rets) {
        hit(p_sa_no);
        return sa_rets(c, blk, s.tail);
    }
    hit(p_sa_on);
    continue_original(c, s.tail);
    return false;
}

// Entries: 2k = U of action k, 2k + 1 = the return of its get_opp_plyrmode.
template <size_t K>
bool sa_entry(gsp_t *c, Blocks &blk)
{
    return sa_at(c, blk, secret_actions[K / 2], K % 2 != 0);
}

template <size_t... K>
bool register_all_sa(std::index_sequence<K...>, std::string &error)
{
    const gsp_native_fn fns[] = {leaf_entry<sa_entry<K>>...};
    for (size_t k = 0; k < sizeof...(K); k++) {
        const SecretAction &s = secret_actions[k / 2];
        if (!register_unless_taken(k % 2 ? s.ret : s.u, 1, fns[k],
                                 k % 2 ? "secret action: return of get_opp_plyrmode" : "secret action: opening")) {
            error = std::string("cannot register native secret action ") + s.name;
            return false;
        }
    }
    return true;
}

}  // namespace

bool register_secret_actions(const SymbolLookup &sym, std::string &error)
{
    if (need(sym, "get_opp_plyrmode", error) != GET_OPP_PLYRMODE) {
        if (error.empty()) error = "WRESTLE.ASM get_opp_plyrmode is not where the secret action table expects";
        return false;
    }
    return register_all_sa(std::make_index_sequence<2 * N_SA>{}, error);
}

}  // namespace wwf::native

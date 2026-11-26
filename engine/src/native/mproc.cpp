// MPROC.ASM process dispatch and WRESTLE.ASM main loop.
#include "native/native.h"
#include "game/mproc.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

// WRESTLE.ASM mainlp: the main loop. process_dispatch (all processes for a tick), then - a13 is 0 there, else the
// original's ERRORLOG - RAND stirred with HCOUNT and sp, switch_unstack, snd_update, PCNT + 1.
namespace ml {
constexpr uint32_t MAINLP = 0xFF81D060u, R_PD = 0xFF81D090u, ML_ERR = 0xFF81D0B0u, MAINPOK = 0xFF81D160u,
                   R_UNSTACK = 0xFF81D240u, R_SND = 0xFF81D270u, UNSTACK = 0xFF81D2F0u, SND_UPDATE = 0xFF8AD7C0u;
constexpr uint32_t RAND_A = 0x0105C450u, HCOUNT_A = 0xC00001C0u, PCNT_A = 0x010F22A0u;
Probe p_ml("mainlp: a tick"), p_ml_err("mainlp: a13 left set (the original)");
}  // namespace ml

bool mainlp_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace ml;
    switch (at) {
    case MAINLP: break;
    case R_PD: goto r_pd;
    case MAINPOK: goto mainpok;
    case R_UNSTACK: goto r_unstack;
    case R_SND: goto r_snd;
    default: return false;
    }
loop:
    hit(p_ml);
    LEAF_BLK(MAINLP, 1);
    gsp_push(c, R_PD);
    game::begin_process_tick(c);
    return false;
r_pd:
    LEAF_BLK(R_PD, 2);
    c->r[A13] = mov(c, c->r[A13]);
    if (!c->z) {
        hit(p_ml_err);
        continue_original(c, ML_ERR);
        return false;
    }
mainpok:
    LEAF_BLK(MAINPOK, 7);
    c->r[A1] = mov_ld(c, RAND_A, 1);
    c->r[A1] = gsp_rl(c, c->r[A1], c->r[A1] & 31);
    c->r[A14] = in_word(c, kInHcount, HCOUNT_A);
    c->r[A1] = gsp_rl(c, c->r[A1], c->r[A14] & 31);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[GSP_SP], 0);
    gsp_st(c, RAND_A, 1, c->r[A1]);
    call_original(c, UNSTACK, R_UNSTACK);
    return false;
r_unstack:
    LEAF_BLK(R_UNSTACK, 1);
    call_original(c, SND_UPDATE, R_SND);                            // calla snd_update
    return false;
r_snd:
    LEAF_BLK(R_SND, 4);
    c->r[A0] = mov_ld(c, PCNT_A, 1);
    c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
    gsp_st(c, PCNT_A, 1, c->r[A0]);
    goto loop;
}
template <uint32_t A>
bool mainlp_entry(gsp_t *c, Blocks &blk)
{
    return mainlp_at(c, blk, A);
}

}  // namespace

bool register_mproc(const SymbolLookup &sym, std::string &error)
{
    if (!game::register_process_lifecycle(sym, error)) return false;
    if (!register_leaves(sym, error, {{"mainlp", ml::MAINLP, leaf_entry<mainlp_entry<ml::MAINLP>>}})) return false;
    if (sym("mainpok") != ml::MAINPOK || sym("switch_unstack") != ml::UNSTACK || sym("RAND") != ml::RAND_A ||
        sym("snd_update") != ml::SND_UPDATE) {
        error = "WRESTLE.ASM is not laid out as expected (mainlp)";
        return false;
    }
    if (!gsp_native_register(ml::R_PD, 1, leaf_entry<mainlp_entry<ml::R_PD>>, "mainlp@after process_dispatch") ||
        !gsp_native_register(ml::MAINPOK, 1, leaf_entry<mainlp_entry<ml::MAINPOK>>, "mainlp@mainpok") ||
        !gsp_native_register(ml::R_UNSTACK, 1, leaf_entry<mainlp_entry<ml::R_UNSTACK>>, "mainlp@after switch_unstack") ||
        !gsp_native_register(ml::R_SND, 1, leaf_entry<mainlp_entry<ml::R_SND>>, "mainlp@after snd_update")) {
        error = "cannot register native mainlp entries";
        return false;
    }
    return true;
}

}  // namespace wwf::native

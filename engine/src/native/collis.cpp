// REACT1.ASM hit entry. Running attacks first check the separation of the two wrestlers.
#include "native/native.h"
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::native {
namespace {
constexpr uint32_t wrestler_hit=0xff9db1f0u, accepted=0xff9db290u;
Probe rejected("wrestler_hit: a run hit that does not count"), reacting("wrestler_hit: a hit (the original)");

bool wrestler_hit_start(gsp_t *c,Blocks &blk)
{
    LEAF_BLK(wrestler_hit,3);
    c->r[game::A14]=mov_ld(c,c->r[game::A10]+eq::plyr::ATTACK_MODE,0);
    if (!gsp_sub(c,c->r[game::A14],eq::plyr::AMODE_RUN,0)) {
        if (!game::call_cpp<game::check_running_hit>(c)) return false;
        if (!c->c) { hit(rejected); leaf_rets(c); return true; }
    }
    hit(reacting);
    continue_original(c,accepted);
    return false;
}
}

bool register_collis(const SymbolLookup &sym,std::string &error)
{
    return register_leaves(sym,error,{{"wrestler_hit",wrestler_hit,leaf_entry<wrestler_hit_start>}});
}
}

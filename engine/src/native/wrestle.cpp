// Adapters used by legacy call_leaf callers of the rewritten game routines.
#include "game/game.h"
#include "native/native.h"

namespace wwf::native {
namespace {
template <void (*F)(gsp_t *)>
bool cpp_leaf(gsp_t *c)
{
    F(c);
    if (c->stop) return false;
    leaf_rets(c);
    return true;
}
}  // namespace
bool get_opp_plyrmode(gsp_t *c, Blocks &) { return cpp_leaf<game::get_opp_plyrmode>(c); }
bool get_process_ptr(gsp_t *c, Blocks &) { return cpp_leaf<game::get_process_ptr>(c); }
bool get_but_val_cur(gsp_t *c, Blocks &) { return cpp_leaf<game::get_but_val_cur>(c); }
bool get_but_val_down(gsp_t *c, Blocks &) { return cpp_leaf<game::get_but_val_down>(c); }
bool get_stick_val_cur(gsp_t *c, Blocks &) { return cpp_leaf<game::get_stick_val_cur>(c); }
bool get_stick_val_down(gsp_t *c, Blocks &) { return cpp_leaf<game::get_stick_val_down>(c); }

namespace {
template <bool (*F)(gsp_t *)>
bool cpp_leaf_b(gsp_t *c)
{
    if (!F(c) || c->stop) return false;
    leaf_rets(c);
    return true;
}
}  // namespace

bool rndrng0(gsp_t *c, Blocks &) { return cpp_leaf<game::rndrng0>(c); }
bool change_image(gsp_t *c, Blocks &) { return cpp_leaf_b<game::change_image>(c); }

bool animate_wrestler1(gsp_t *c, Blocks &) { return cpp_leaf_b<game::animate_wrestler1>(c); }
bool animate_wrestler2(gsp_t *c, Blocks &) { return cpp_leaf_b<game::animate_wrestler2>(c); }
bool change_anim1(gsp_t *c, Blocks &) { return cpp_leaf_b<game::change_anim1>(c); }
bool change_anim1a(gsp_t *c, Blocks &) { return cpp_leaf_b<game::change_anim1a>(c); }
bool change_anim2(gsp_t *c, Blocks &) { return cpp_leaf_b<game::change_anim2>(c); }
bool change_anim2a(gsp_t *c, Blocks &) { return cpp_leaf_b<game::change_anim2a>(c); }

}  // namespace wwf::native

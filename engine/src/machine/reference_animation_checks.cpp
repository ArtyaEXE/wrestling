// Compatibility entry points for the original animation programs and their register results.
#include "game/animation_check_state.h"
#include "game/ladder_match.h"
#include "game/lifebar.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace N = eq::anim;
namespace G = eq::game;
using namespace animation_check_state;

uint32_t moved(gsp_t *c, unsigned reg, uint32_t value)
{
    set_result_flags(c,value);
    return c->r[reg]=value;
}

uint32_t field(gsp_t *c,uint32_t offset) { return rd_word(c,c->r[A13]+offset); }

void animation_status(gsp_t *c,unsigned reg,bool set)
{
    const auto mode=moved(c,reg,field(c,P::ANIMODE));
    const auto next=set ? mode|N::MODE_STATUS : mode&~N::MODE_STATUS;
    c->z=next==0;
    wr_word(c,c->r[A13]+P::ANIMODE,c->r[reg]=next);
}

bool moving_backward(gsp_t *c)
{
    auto &r=c->r;
    r[A0]=rd_long(c,r[A13]+P::OBJ_XVEL);
    moved(c,A14,field(c,P::FACING_DIR));
    if (!(r[A14]&G::MOVE_RIGHT)) r[A0]=gsp_sub(c,0,r[A0],0);
    moved(c,A0,r[A0]);
    if (c->n) native::hit(backward);
    return c->n;
}

bool check_delay(gsp_t *c,uint32_t timestamp,unsigned window)
{
    const auto slot=c->r[A13]+timestamp;
    c->r[A14]=rd_long(c,slot);
    const auto now=rd_long(c,match.tick);
    wr_long(c,slot,now);
    c->r[A0]=gsp_sub(c,now,c->r[A14],0);
    gsp_sub(c,c->r[A0],window,0);
    const bool delayed=c->n^c->v;
    native::hit(delayed ? recent : expired);
    animation_status(c,A1,delayed);
    return true;
}
bool stop_backward_slide(gsp_t *c)
{
    if (moving_backward(c)) {
        c->r[A14]=0; c->z=1;
        wr_long(c,c->r[A13]+P::OBJ_XVEL,0);
    }
    return true;
}

bool stop_backward_motion(gsp_t *c)
{
    if (moving_backward(c)) {
        c->r[A14]=0; c->z=1;
        wr_long(c,c->r[A13]+P::OBJ_XVEL,0);
        wr_long(c,c->r[A13]+P::OBJ_ZVEL,0);
    }
    return true;
}

bool halve_backward_speed(gsp_t *c)
{
    if (moving_backward(c)) {
        const auto speed=moved(c,A0,rd_long(c,c->r[A13]+P::OBJ_XVEL));
        wr_long(c,c->r[A13]+P::OBJ_XVEL,c->r[A0]=gsp_sra(c,speed,1));
    }
    return true;
}

bool drift_from_ropes(gsp_t *c)
{
    const auto z=moved(c,A0,field(c,P::OBJ_ZPOSINT));
    gsp_sub(c,z,0x510,0);
    const bool front=!(c->n^c->v) && !c->z;
    if (!front) {
        gsp_sub(c,z,0x442,0);
        if (!(c->n^c->v) && !c->z) return true;
    }
    native::hit(slide);
    wr_long(c,c->r[A13]+P::OBJ_ZVEL,moved(c,A0,front ? 0u-0x24000 : 0x24000));
    return true;
}

bool drift_to_center(gsp_t *c)
{
    if (moved(c,A1,field(c,P::INRING))) return true;
    const auto x=field(c,P::OBJ_XPOSINT);
    const auto dx=x-eq::display::RING_X_MID;
    c->r[A0]=int32_t(dx)<0 ? 0u-dx : dx;
    gsp_sub(c,c->r[A0],0x60,0);
    if (c->n^c->v) return true;
    gsp_sub(c,x,eq::display::RING_X_MID,0);
    const bool right=!(c->n^c->v) && !c->z;
    native::hit(drift);
    wr_long(c,c->r[A13]+P::OBJ_XVEL,moved(c,A0,right ? 0u-(3u<<16) : 3u<<16));
    return true;
}

bool avoid_side_rope(gsp_t *c)
{
    animation_status(c,A1,false);
    const auto slot=gsp_add(c,32*field(c,P::CLOSEST_NUM),match.roster,0);
    const auto other=rd_long(c,slot);
    if (moved(c,A0,rd_word(c,other+P::INRING))) return true;
    const auto x=field(c,P::OBJ_XPOSINT);
    gsp_sub(c,x,eq::display::RING_X_MID,0);
    const bool right=!(c->n^c->v) && !c->z;
    const auto speed=moved(c,A0,rd_long(c,c->r[A13]+P::OBJ_XVEL));
    if ((int32_t(speed)<0)==right) return true;
    native::hit(redirected);
    wr_long(c,c->r[A13]+P::OBJ_XVEL,moved(c,A0,right ? 0u-0x18000 : 0x18000));
    animation_status(c,A1,true);
    return true;
}

bool drive_forward(gsp_t *c)
{
    const bool right=(moved(c,A14,field(c,P::FACING_DIR)) & G::MOVE_RIGHT)!=0;
    const auto speed=int32_t(moved(c,A0,rd_long(c,c->r[A13]+P::OBJ_XVEL)));
    if (right ? speed>0 : speed<0) return true;
    wr_long(c,c->r[A13]+P::OBJ_XVEL,moved(c,A0,right ? 2u<<16 : 0u-(2u<<16)));
    c->r[A0]=0; c->z=1;
    wr_long(c,c->r[A13]+P::OBJ_ZVEL,0);
    return true;
}

bool super_kick_delay(gsp_t *c)
{
    if (!moved(c,A0,rd_word(c,match.rumble))) return check_delay(c,P::LAST_SKICK,120);
    animation_status(c,A1,false);
    return true;
}
bool fling_delay(gsp_t *c) { return check_delay(c,P::LAST_FLING,180); }
bool hip_toss_delay(gsp_t *c) { return check_delay(c,P::LAST_HIPTOSS,180); }

bool check_dead_mode(gsp_t *c)
{
    const auto health = read_player_health(c, field(c, P::PLYRNUM));
    if (!health) {
        native::hit(dead);
        animation_status(c,A1,true);
        wr_word(c,c->r[A13]+P::PLYRMODE,moved(c,A1,P::MODE_DEAD));
    } else {
        c->r[A1]=field(c,P::ANIMODE)&~N::MODE_STATUS;
        const auto mode=moved(c,A0,field(c,P::PLYRMODE));
        if (!gsp_sub(c,mode,P::MODE_DEAD,0)) {
            c->r[A1]|=N::MODE_STATUS;
            c->z=!c->r[A1];
        }
        wr_word(c,c->r[A13]+P::ANIMODE,c->r[A1]);
    }
    return true;
}

bool knock_out_drone(gsp_t *c)
{
    bool last=moved(c,A14,rd_word(c,match.rumble))!=0;
    if (!last) { const Frame frame(c); last=eight_on_one(c); }
    if (last && moved(c,A14,rd_word(c,match.wrestlers))) return true;
    const auto type=moved(c,A14,field(c,P::PLYR_TYPE));
    if (gsp_sub(c,type,P::PTYPE_DRONE,0)) return true;
    const auto flags=moved(c,A14,field(c,P::STATUS_FLAGS));
    for (auto mask : {1u<<P::B_PINNED,1u<<P::B_NO_KO}) {
        c->z=!(flags&mask);
        if (!c->z) return true;
    }
    native::hit(knockout);
    c->r[A14]=flags|P::M_KOD; c->z=!c->r[A14];
    wr_word(c,c->r[A13]+P::STATUS_FLAGS,c->r[A14]);
    return true;
}

bool allow_pin(gsp_t *c)
{
    c->r[A14]=moved(c,A14,field(c,P::STATUS_FLAGS))|P::M_PINABLE;
    c->z=!c->r[A14];
    wr_word(c,c->r[A13]+P::STATUS_FLAGS,c->r[A14]);
    return true;
}

bool check_victory_pose(gsp_t *c)
{
    const auto flags=rd_long(c,c->r[A13]+P::STATUS_FLAGS);
    animation_status(c,A14,!(flags&(1u<<P::B_DID_RAISEARM)));
    return true;
}

bool clear_held_buttons(gsp_t *c)
{
    c->r[A14]=0; c->z=1;
    const auto other=moved(c,A0,rd_long(c,c->r[A13]+P::ATTACH_PROC));
    for (const auto count : {P::PUNCHB_COUNT,P::BLOCKB_COUNT,P::SPUNCHB_COUNT,P::KICKB_COUNT,P::SKICKB_COUNT})
        wr_word(c,other+count,0);
    return true;
}

bool run_reference_check(gsp_t *c, AnimationCheck check)
{
    switch (check) {
    case AnimationCheck::stop_backward_slide: return stop_backward_slide(c);
    case AnimationCheck::stop_backward_motion: return stop_backward_motion(c);
    case AnimationCheck::halve_backward_speed: return halve_backward_speed(c);
    case AnimationCheck::drift_from_ropes: return drift_from_ropes(c);
    case AnimationCheck::drift_to_center: return drift_to_center(c);
    case AnimationCheck::avoid_side_rope: return avoid_side_rope(c);
    case AnimationCheck::drive_forward: return drive_forward(c);
    case AnimationCheck::super_kick_delay: return super_kick_delay(c);
    case AnimationCheck::fling_delay: return fling_delay(c);
    case AnimationCheck::hip_toss_delay: return hip_toss_delay(c);
    case AnimationCheck::check_dead_mode: return check_dead_mode(c);
    case AnimationCheck::knock_out_drone: return knock_out_drone(c);
    case AnimationCheck::allow_pin: return allow_pin(c);
    case AnimationCheck::check_victory_pose: return check_victory_pose(c);
    case AnimationCheck::clear_held_buttons: return clear_held_buttons(c);
    }
    return false;
}

int check_entry(gsp_t *c)
{
    const auto check = animation_check_at(c->pc);
    if (!check) return 0;
    return run_reference_check(c, *check) ? returns(c) : 1;
}

} // namespace

bool try_player_animation_check(gsp_t *, uint32_t, AnimationCheck) { return false; }

bool invoke_reference_animation_check(gsp_t *c, AnimationCheck check)
{
    return call_cpp<run_reference_check>(c, {}, 1, check);
}

bool register_reference_animation_checks(const Symbols &s)
{
    for (const auto &binding : animation_check_bindings) {
        const auto target = s(binding.symbol);
        if (!s.error.empty()) return false;
        if (!register_native_entry(target, check_entry, binding.symbol)) {
            s.error = std::string("cannot register reference animation check ") + binding.symbol;
            return false;
        }
    }
    return true;
}

} // namespace wwf::game

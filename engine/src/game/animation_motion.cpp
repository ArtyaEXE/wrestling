// ANIM.ASM LEAPATOPP, LEAPATPOS and SLIDEATOPP. Positions and velocities are signed 16.16.
#include "game/integer_math.h"
#include "game/animation_motion.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace N = eq::anim;
namespace G = eq::game;
constexpr auto script_pc = P::ANIPC - P::ANIMODE;
constexpr uint32_t height_bias = 256u << 16;
struct { uint32_t opponents, x, z, y; } target;

int32_t signed_value(uint32_t value) { return static_cast<int32_t>(value); }
uint32_t magnitude(uint32_t value) { return signed_value(value) < 0 ? 0u - value : value; }
uint32_t body(gsp_t *c, uint32_t field) { return rd_word(c,c->r[A13]+field); }
uint32_t argument(gsp_t *c, unsigned word) { return rd_word(c,c->r[A4]+16*word); }

void select_opponent(gsp_t *c)
{
    c->r[A11] = rd_long(c,target.opponents + 32*body(c,P::CLOSEST_NUM));
}

uint32_t x_offset(gsp_t *c, uint32_t offset, uint32_t who)
{
    c->r[A14] = rd_word(c, who+P::OBJ_CONTROL);
    return c->r[A14] & eq::display::M_FLIPH ? 0u-offset : offset;
}

void predict_leap(gsp_t *c)
{
    auto &r=c->r;
    const auto other=r[A11];
    r[A5]=rd_long(c,other+P::OBJ_XVEL);
    r[A14]=rd_word(c,other+P::PLYRMODE);
    // The original tests the incoming A0 before consulting the closest side rope.
    if (r[A14]==P::MODE_RUNNING && !r[A0]) {
        r[A1]=rd_word(c,other+P::OBJ_XPOSINT);
        const bool towards_rope = signed_value(r[A5]) > 0 ? signed_value(r[A1]) >= int(eq::ring::RING_X_CENTER)
                                                           : signed_value(r[A1]) <= int(eq::ring::RING_X_CENTER);
        if (towards_rope) {
            save_register(c,r[A13]); r[A13]=other;
            { const Frame frame(c); get_rope_x(c); }
            r[A13]=restore_register(c);
            r[A1]=rd_word(c,other+P::OBJ_XPOSINT);
            if (magnitude(r[A0]-r[A1])<=70) r[A5]=0;
        }
    }
    r[A6]=rd_long(c,other+P::OBJ_ZVEL); r[A7]=rd_long(c,other+P::OBJ_YVEL);
    r[A8]=(rd_word(c,other+P::GROUND_Y)<<16)+height_bias;
    r[A1]=rd_long(c,other+P::OBJ_XPOS); r[A2]=rd_long(c,other+P::OBJ_ZPOS);
    r[A3]=rd_long(c,other+P::OBJ_YPOS)+height_bias;
    r[A0]=argument(c,0);
    r[A14]=rd_long(c,r[A13]+P::OBJ_GRAVITY);
    do {
        // With zero vertical speed the remaining ticks are pure fixed-point translation.
        if (!r[A7]) {
            r[A1]+=r[A5]*r[A0]; r[A2]+=r[A6]*r[A0]; r[A0]=0;
            break;
        }
        r[A1]+=r[A5]; r[A2]+=r[A6]; r[A3]+=r[A7];
        r[A7]-=r[A14];
        if (signed_value(r[A8])<=signed_value(r[A3])) { r[A3]=r[A8]; break; }
    } while (--r[A0]);
    r[A3]-=height_bias;
    wr_long(c,target.x,r[A1]); wr_long(c,target.z,r[A2]); wr_long(c,target.y,r[A3]);
}

void choose_target(gsp_t *c, unsigned spec, bool allow_ground)
{
    auto &r=c->r;
    r[A0]=argument(c,spec);
    if (signed_value(r[A0])<0) return;
    const bool ground=allow_ground && (r[A0]&P::TGT_GROUND);
    if (ground) r[A0]&=~P::TGT_GROUND;
    { const Frame frame(c); set_target_offsets(c); }
    if (ground) { const Frame frame(c); tgt_ground(c); }
}

void horizontal_points(gsp_t *c, unsigned attacker_x)
{
    auto &r=c->r;
    r[A0]=x_offset(c,body(c,P::TGT_XOFF)<<16,r[A11]);
    r[A1]=rd_long(c,target.x)+r[A0];
    r[A0]=x_offset(c,argument(c,attacker_x)<<16,r[A13]);
    r[A2]=rd_long(c,r[A13]+P::OBJ_XPOS)+r[A0];
}

void limit_axis(gsp_t *c, unsigned limit_word, unsigned stored, uint32_t velocity)
{
    auto &r=c->r;
    r[A14]=magnitude(r[A1]); r[A0]=argument(c,limit_word);
    if (signed_value(r[A0])>=0) {
        r[A0]<<=16;
        if (signed_value(r[A0])<signed_value(r[A14])) {
            if (signed_value(r[A1])<=0) r[A0]=0u-r[A0];
            r[A1]=r[A0];
        }
    }
    r[stored]=r[A1]; r[A0]=argument(c,0);
    r[A1] = signed_quotient(c, r[A1], r[A0]);
    wr_long(c,r[A13]+velocity,r[A1]);
}

// If the whole horizontal displacement is too large, scale both velocity components by max/distance in 8.8.
void limit_distance(gsp_t *c)
{
    auto &r=c->r;
    const auto dx = magnitude(r[A5]) >> 16;
    r[A5] = low_product(c, dx, dx);
    r[A6] = magnitude(r[A6]) >> 16;
    r[A1] = low_product(c, r[A6], r[A6]);
    r[A0]=r[A1]+r[A5];
    { const Frame frame(c); square_root(c); }
    if (signed_value(r[A9])>signed_value(r[A0])) return;
    r[A9] = unsigned_quotient(c, r[A9] << 8, r[A0]);
    for (auto field : {P::OBJ_XVEL,P::OBJ_ZVEL}) {
        r[A0] = rd_long(c, r[A13] + field);
        r[A1] = r[A9] * gsp_sext(r[A0], c->fs[1]);
        r[A1]=gsp_sra(c,r[A1],8); wr_long(c,r[A13]+field,r[A1]);
    }
}

void gravity_term(gsp_t *c)
{
    auto &r=c->r;
    const auto ticks_squared = low_product(c, r[A8], r[A8]);
    r[A0] = rd_long(c, r[A13] + P::OBJ_GRAVITY);
    r[A1] = low_product(c, ticks_squared, r[A0]) >> 1;
}
}

void bind_animation_motion(const Symbols &s)
{
    target={s("process_ptrs"),s("oppx"),s("oppz"),s("oppy")};
    bind_animation_geometry(s);
    bind_rope_edges(s);
}

void slide_at_opponent(gsp_t *c, uint32_t wrestler, uint32_t ticks, uint32_t velocity, int16_t target_area)
{
    const auto closest = gsp_rd(c, wrestler + P::CLOSEST_NUM, 16);
    const auto opponent = rd_long(c, target.opponents + 32 * closest);
    if (gsp_rd(c, wrestler + P::INRING, 16) != gsp_rd(c, opponent + P::INRING, 16)) return;

    auto y = rd_long(c, opponent + P::OBJ_YPOS) + height_bias;
    const auto dy = rd_long(c, opponent + P::OBJ_YVEL);
    if (dy) {
        const auto ground = (gsp_rd(c, opponent + P::GROUND_Y, 16) << 16) + height_bias;
        uint32_t remaining = ticks;
        do {
            y += dy;
            if (signed_value(y) >= signed_value(ground)) {
                ticks = ticks - remaining + 1;
                y = ground;
                break;
            }
        } while (--remaining);
    }
    wr_long(c, target.x, rd_long(c, opponent + P::OBJ_XPOS) + ticks * rd_long(c, opponent + P::OBJ_XVEL));
    wr_long(c, target.z, rd_long(c, opponent + P::OBJ_ZPOS) + ticks * rd_long(c, opponent + P::OBJ_ZVEL));
    wr_long(c, target.y, y - height_bias);
    if (target_area >= 0) apply_target_area(c, wrestler, opponent, target_area);

    const auto facing = gsp_rd(c, wrestler + P::FACING_DIR, 16);
    wr_long(c, wrestler + P::OBJ_XVEL, facing & (1u << G::MOVE_RIGHT_BIT) ? velocity : 0u - velocity);
}

void leap_at_opponent(gsp_t *c)
{
    auto &r=c->r;
    wr_long(c,r[A10]+script_pc,r[A14]=r[A4]+160);
    select_opponent(c);
    predict_leap(c);
    choose_target(c,6,true);
    horizontal_points(c,7);
    r[A1]-=r[A2]; limit_axis(c,2,A5,P::OBJ_XVEL);
    r[A0]=body(c,P::TGT_ZOFF)<<16; r[A1]=rd_long(c,target.z)+r[A0];
    r[A0]=argument(c,9)<<16; r[A2]=rd_long(c,r[A13]+P::OBJ_ZPOS)+r[A0];
    r[A1]-=r[A2]; limit_axis(c,3,A6,P::OBJ_ZVEL);
    r[A9]=argument(c,1);
    if (signed_value(r[A9])>=0) limit_distance(c);
    r[A8]=argument(c,0); gravity_term(c);
    r[A0]=rd_long(c,target.y)+(body(c,P::TGT_YOFF)<<16);
    r[A14]=argument(c,8)<<16; r[A2]=rd_long(c,r[A13]+P::OBJ_YPOS)+r[A14];
    r[A0]-=r[A2]; r[A1]+=r[A0];
    if (signed_value(r[A1])<0) r[A1]=0;
    else {
        r[A1] = unsigned_quotient(c, r[A1], r[A8]);
        r[A0]=rd_long(c,r[A4]+64);
        if (signed_value(r[A0])<signed_value(r[A1])) r[A1]=r[A0];
    }
    wr_long(c,r[A13]+P::OBJ_YVEL,r[A1]);
    r[A0]=rd_word(c,r[A11]+P::INRING); r[A1]=body(c,P::INRING);
    if (gsp_sub(c,r[A1],r[A0],0)==0) return;
    r[A14]=body(c,P::ANIMODE);
    if (r[A14]&(1u<<N::MODE_NOGRAVITY_BIT)) {
        r[A14]=body(c,P::GROUND_Y); r[A0]=body(c,P::OBJ_YPOSINT)-r[A14]-80;
        if (signed_value(r[A0])>=0) return;
    }
    wr_long(c,r[A13]+P::OBJ_XVEL,0); wr_long(c,r[A13]+P::OBJ_ZVEL,0);
    wr_long(c,r[A13]+P::OBJ_YVEL,r[A14]=5u<<16);
}

void leap_at_position(gsp_t *c)
{
    auto &r=c->r;
    auto next=[&] { const auto value=rd_word(c,r[A4]); r[A4]+=16; return value; };
    r[A8]=next(); r[A9]=next();
    r[A1]=body(c,P::TGT_XOFF)<<16; r[A0]=x_offset(c,next()<<16,r[A13]);
    r[A2]=rd_long(c,r[A13]+P::OBJ_XPOS)+r[A0];
    r[A5] = r[A1] - r[A2];
    r[A0] = r[A8];
    r[A1] = signed_quotient(c, r[A5], r[A0]);
    wr_long(c,r[A13]+P::OBJ_XVEL,r[A1]);
    gravity_term(c);
    r[A0]=body(c,P::TGT_YOFF)<<16; r[A14]=next()<<16;
    r[A2]=rd_long(c,r[A13]+P::OBJ_YPOS)-r[A14]; r[A0]-=r[A2]; r[A1]+=r[A0];
    r[A1] = unsigned_quotient(c, r[A1], r[A8]);
    if (signed_value(r[A1])>=0xf0000) r[A1]=0xf0000;
    wr_long(c,r[A13]+P::OBJ_YVEL,r[A1]);
    r[A1]=body(c,P::TGT_ZOFF)<<16; r[A0]=next()<<16;
    r[A2]=rd_long(c,r[A13]+P::OBJ_ZPOS)+r[A0];
    r[A6] = r[A1] - r[A2];
    r[A0] = r[A8];
    r[A1] = signed_quotient(c, r[A6], r[A0]);
    wr_long(c,r[A13]+P::OBJ_ZVEL,r[A1]);
    limit_distance(c);
    wr_long(c,r[A10]+script_pc,r[A4]);
}
}

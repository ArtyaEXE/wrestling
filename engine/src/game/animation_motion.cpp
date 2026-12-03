// Motion commands take explicit script and fighter inputs. Positions and velocities are signed 16.16.
#include "game/animation_motion.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace N = eq::anim;
namespace G = eq::game;
constexpr uint32_t height_bias = 256u << 16;
struct { uint32_t opponents, x, z, y; } target;

int32_t signed_value(uint32_t value) { return static_cast<int32_t>(value); }
uint32_t magnitude(uint32_t value) { return signed_value(value) < 0 ? 0u - value : value; }

uint32_t signed_word(gsp_t *c, uint32_t address)
{
    return static_cast<uint32_t>(static_cast<int16_t>(gsp_rd(c, address, 16)));
}

uint32_t argument(gsp_t *c, uint32_t args, unsigned word)
{
    return signed_word(c, args + 16 * word);
}

uint32_t x_offset(gsp_t *c, uint32_t offset, uint32_t fighter)
{
    return gsp_rd(c, fighter + P::OBJ_CONTROL, 16) & eq::display::M_FLIPH ? 0u - offset : offset;
}

uint32_t signed_ratio(uint32_t displacement, uint32_t ticks)
{
    // Widen the quotient so the signed 32-bit overflow case retains its wrapped bit pattern.
    return ticks ? static_cast<uint32_t>(int64_t(signed_value(displacement)) / signed_value(ticks)) : displacement;
}

uint32_t unsigned_ratio(uint32_t value, uint32_t divisor)
{
    return divisor ? value / divisor : value;
}

uint32_t predict_leap(gsp_t *c, uint32_t wrestler, uint32_t opponent, uint32_t remaining)
{
    const auto dx = rd_long(c, opponent + P::OBJ_XVEL);
    const auto dz = rd_long(c, opponent + P::OBJ_ZVEL);
    auto dy = rd_long(c, opponent + P::OBJ_YVEL);
    const auto ground = (signed_word(c, opponent + P::GROUND_Y) << 16) + height_bias;
    auto x = rd_long(c, opponent + P::OBJ_XPOS);
    auto z = rd_long(c, opponent + P::OBJ_ZPOS);
    auto y = rd_long(c, opponent + P::OBJ_YPOS) + height_bias;
    const auto gravity = rd_long(c, wrestler + P::OBJ_GRAVITY);
    // The command entry supplies a nonzero handler address. The old A0 == 0 rope gate is bypassed.
    do {
        if (!dy) {
            x += dx * remaining;
            z += dz * remaining;
            break;
        }
        x += dx;
        z += dz;
        y += dy;
        dy -= gravity;
        if (signed_value(ground) <= signed_value(y)) {
            y = ground;
            break;
        }
    } while (--remaining);
    wr_long(c, target.x, x);
    wr_long(c, target.z, z);
    const auto predicted_y = y - height_bias;
    wr_long(c, target.y, predicted_y);
    return predicted_y;
}

uint32_t clamp_axis(uint32_t delta, uint32_t limit)
{
    if (signed_value(limit) < 0) return delta;
    const auto maximum = limit << 16;
    if (signed_value(maximum) >= signed_value(magnitude(delta))) return delta;
    return signed_value(delta) <= 0 ? 0u - maximum : maximum;
}

// Scale both horizontal velocities by max/distance in 8.8.
void limit_distance(gsp_t *c, uint32_t wrestler, uint32_t dx, uint32_t dz, uint32_t maximum)
{
    const auto x = magnitude(dx) >> 16;
    const auto z = magnitude(dz) >> 16;
    const auto distance = table_square_root(c, x * x + z * z);
    if (signed_value(maximum) > signed_value(distance)) return;
    const auto scale = unsigned_ratio(maximum << 8, distance);
    for (auto field : {P::OBJ_XVEL, P::OBJ_ZVEL}) {
        const auto velocity = rd_long(c, wrestler + field);
        wr_long(c, wrestler + field, static_cast<uint32_t>(signed_value(scale * velocity) >> 8));
    }
}

uint32_t gravity_term(gsp_t *c, uint32_t wrestler, uint32_t ticks)
{
    return (ticks * ticks * rd_long(c, wrestler + P::OBJ_GRAVITY)) >> 1;
}
}

void bind_animation_motion(const Symbols &s)
{
    target = {s("process_ptrs"), s("oppx"), s("oppz"), s("oppy")};
    bind_animation_geometry(s);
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

uint32_t leap_at_opponent(gsp_t *c, uint32_t wrestler, uint32_t args)
{
    const auto closest = signed_word(c, wrestler + P::CLOSEST_NUM);
    const auto opponent = rd_long(c, target.opponents + 32 * closest);
    const auto ticks = argument(c, args, 0);
    const auto predicted_y = predict_leap(c, wrestler, opponent, ticks);

    const auto area = argument(c, args, 6);
    if (signed_value(area) >= 0) {
        apply_target_area(c, wrestler, opponent, area & ~P::TGT_GROUND);
        if (area & P::TGT_GROUND) wr_word(c, wrestler + P::TGT_YOFF, 0);
    }

    const auto target_x = rd_long(c, target.x) + x_offset(c, signed_word(c, wrestler + P::TGT_XOFF) << 16, opponent);
    const auto fighter_x = rd_long(c, wrestler + P::OBJ_XPOS) + x_offset(c, argument(c, args, 7) << 16, wrestler);
    const auto dx = clamp_axis(target_x - fighter_x, argument(c, args, 2));
    wr_long(c, wrestler + P::OBJ_XVEL, signed_ratio(dx, ticks));

    const auto target_z = rd_long(c, target.z) + (signed_word(c, wrestler + P::TGT_ZOFF) << 16);
    const auto fighter_z = rd_long(c, wrestler + P::OBJ_ZPOS) + (argument(c, args, 9) << 16);
    const auto dz = clamp_axis(target_z - fighter_z, argument(c, args, 3));
    wr_long(c, wrestler + P::OBJ_ZVEL, signed_ratio(dz, ticks));
    const auto maximum = argument(c, args, 1);
    if (signed_value(maximum) >= 0) limit_distance(c, wrestler, dx, dz, maximum);

    const auto target_y = predicted_y + (signed_word(c, wrestler + P::TGT_YOFF) << 16);
    const auto fighter_y = rd_long(c, wrestler + P::OBJ_YPOS) + (argument(c, args, 8) << 16);
    const auto rise = gravity_term(c, wrestler, ticks) + target_y - fighter_y;
    uint32_t y_velocity = 0;
    if (signed_value(rise) >= 0) {
        y_velocity = unsigned_ratio(rise, ticks);
        const auto limit = rd_long(c, args + 4 * 16);
        if (signed_value(limit) < signed_value(y_velocity)) y_velocity = limit;
    }
    wr_long(c, wrestler + P::OBJ_YVEL, y_velocity);

    if (gsp_rd(c, wrestler + P::INRING, 16) == gsp_rd(c, opponent + P::INRING, 16)) return predicted_y;
    if (gsp_rd(c, wrestler + P::ANIMODE, 16) & (1u << N::MODE_NOGRAVITY_BIT)) {
        const auto height = signed_word(c, wrestler + P::OBJ_YPOSINT);
        const auto ground = signed_word(c, wrestler + P::GROUND_Y);
        if (signed_value(height - ground - 80) >= 0) return predicted_y;
    }
    wr_long(c, wrestler + P::OBJ_XVEL, 0);
    wr_long(c, wrestler + P::OBJ_ZVEL, 0);
    wr_long(c, wrestler + P::OBJ_YVEL, 5u << 16);
    return predicted_y;
}

void leap_at_position(gsp_t *c, uint32_t wrestler, uint32_t args)
{
    const auto ticks = argument(c, args, 0);
    const auto maximum = argument(c, args, 1);
    const auto target_x = signed_word(c, wrestler + P::TGT_XOFF) << 16;
    const auto fighter_x = rd_long(c, wrestler + P::OBJ_XPOS) + x_offset(c, argument(c, args, 2) << 16, wrestler);
    const auto dx = target_x - fighter_x;
    wr_long(c, wrestler + P::OBJ_XVEL, signed_ratio(dx, ticks));

    const auto target_y = signed_word(c, wrestler + P::TGT_YOFF) << 16;
    const auto fighter_y = rd_long(c, wrestler + P::OBJ_YPOS) - (argument(c, args, 3) << 16);
    const auto rise = gravity_term(c, wrestler, ticks) + target_y - fighter_y;
    const auto y_velocity = unsigned_ratio(rise, ticks);
    wr_long(c, wrestler + P::OBJ_YVEL, signed_value(y_velocity) >= 0xf0000 ? 0xf0000 : y_velocity);

    const auto target_z = signed_word(c, wrestler + P::TGT_ZOFF) << 16;
    const auto fighter_z = rd_long(c, wrestler + P::OBJ_ZPOS) + (argument(c, args, 4) << 16);
    const auto dz = target_z - fighter_z;
    wr_long(c, wrestler + P::OBJ_ZVEL, signed_ratio(dz, ticks));
    limit_distance(c, wrestler, dx, dz, maximum);
}
}

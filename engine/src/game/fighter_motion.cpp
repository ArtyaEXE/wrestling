#include "game/fighter_motion.h"
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {

namespace P = eq::plyr;

FighterMotion *motion(gsp_t *c, uint32_t fighter)
{
    return c->camera_ram_base ? machine::machine_of(c)->fighter_motion(fighter) : nullptr;
}

bool indexed_camera_position(gsp_t *c, FixedPosition table, uint32_t index)
{
    return c->camera_ram_base && table.x == c->camera_ram_base + 32 && index < CameraPositions::entries;
}

} // namespace

FixedPosition fighter_position(gsp_t *c, uint32_t fighter)
{
    if (const auto *body = motion(c, fighter)) return body->position.value();
    return {rd_long(c, fighter + P::OBJ_XPOS), rd_long(c, fighter + P::OBJ_YPOS), rd_long(c, fighter + P::OBJ_ZPOS)};
}

ContactBounds fighter_contact(gsp_t *c, uint32_t fighter)
{
    if (c->fs[0] == 16)
        if (const auto *body = motion(c, fighter)) {
            const auto [x1, x2, y1, y2, z1, z2] = body->contact;
            const auto field = [&](uint16_t word) { return c->fe[0] ? gsp_sext(word, 16) : uint32_t(word); };
            return {field(x1), field(x2), field(y1), field(y2), field(z1), field(z2)};
        }
    const auto read = [&](uint32_t field) { return rd_word(c, fighter + field); };
    return {read(P::OBJ_COLLX1), read(P::OBJ_COLLX2), read(P::OBJ_COLLY1),
            read(P::OBJ_COLLY2), read(P::OBJ_COLLZ1), read(P::OBJ_COLLZ2)};
}

BoxShape fighter_attack_shape(gsp_t *c, uint32_t fighter)
{
    if (c->fs[0] == 16)
        if (const auto *body = motion(c, fighter)) {
            const auto [x, y, z, width, height, depth] = body->attack;
            const auto field = [&](uint16_t word) { return c->fe[0] ? gsp_sext(word, 16) : uint32_t(word); };
            return {field(x), field(y), field(z), field(width), field(height), field(depth)};
        }
    const auto read = [&](uint32_t field) { return rd_word(c, fighter + field); };
    return {read(P::OBJ_ATTXOFF), read(P::OBJ_ATTYOFF), read(P::OBJ_ATTZOFF),
            read(P::OBJ_ATTWIDTH), read(P::OBJ_ATTHEIGHT), read(P::OBJ_ATTDEPTH)};
}

void store_fighter_contact(gsp_t *c, uint32_t fighter, ContactBounds bounds)
{
    if (auto *body = motion(c, fighter)) {
        body->contact = {uint16_t(bounds.x1), uint16_t(bounds.x2), uint16_t(bounds.y1),
                         uint16_t(bounds.y2), uint16_t(bounds.z1), uint16_t(bounds.z2)};
        return;
    }
    wr_word(c, fighter + P::OBJ_COLLX1, bounds.x1);
    wr_word(c, fighter + P::OBJ_COLLX2, bounds.x2);
    wr_word(c, fighter + P::OBJ_COLLY1, bounds.y1);
    wr_word(c, fighter + P::OBJ_COLLY2, bounds.y2);
    wr_word(c, fighter + P::OBJ_COLLZ1, bounds.z1);
    wr_word(c, fighter + P::OBJ_COLLZ2, bounds.z2);
}

void store_fighter_axis(gsp_t *c, uint32_t fighter, bool z_axis, uint32_t whole)
{
    if (auto *body = motion(c, fighter)) {
        auto &axis = z_axis ? body->position.z : body->position.x;
        axis.whole = static_cast<uint16_t>(whole);
        return;
    }
    wr_word(c, fighter + (z_axis ? P::OBJ_ZPOSINT : P::OBJ_XPOSINT), whole);
}

FixedPosition camera_position(gsp_t *c, FixedPosition table, uint32_t slot)
{
    const uint32_t index = slot + 1, offset = slot * 32;
    if (indexed_camera_position(c, table, index)) return machine::machine_of(c)->camera_positions.read(index);
    return {rd_long(c, table.x + offset), rd_long(c, table.y + offset), rd_long(c, table.z + offset)};
}

void store_camera_position(gsp_t *c, FixedPosition table, uint32_t slot, FixedPosition position)
{
    const uint32_t index = slot + 1, offset = slot * 32;
    if (indexed_camera_position(c, table, index)) {
        machine::machine_of(c)->camera_positions.write(index, position);
        return;
    }
    wr_long(c, table.x + offset, position.x);
    wr_long(c, table.y + offset, position.y);
    wr_long(c, table.z + offset, position.z);
}

} // namespace wwf::game

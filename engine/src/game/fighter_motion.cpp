#include "game/fighter_motion.h"
#include "game/drone_state.h"
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include "game/state_access.h"

namespace wwf::game {
namespace {

namespace P = eq::plyr;

constexpr std::array target_fields{P::CLOSEST_DIST, P::CLOSEST_XDIST, P::CLOSEST_YDIST, P::CLOSEST_ZDIST, P::CLOSEST_NUM};
constexpr std::array grapple_fields{
    P::ATTACH_XOFF, P::ATTACH_YOFF, P::ATTACH_ZOFF, P::ATTACHIMG_XOFF, P::ATTACHIMG_YOFF, P::ATTACHIMG_ZOFF};

struct ActivityField {
    uint32_t offset;
    uint16_t FighterActivity::*member;
};

constexpr ActivityField activity_fields[] = {
    {P::ROLL_POS, &FighterActivity::roll_position},
    {P::GETUP_TIME, &FighterActivity::getup_time},
    {P::CAN_MOVE_DIR, &FighterActivity::allowed_directions},
    {P::CAN_MOVE_TEMP, &FighterActivity::temporary_directions},
    {P::X_BOUND, &FighterActivity::x_bound},
    {P::Z_BOUND, &FighterActivity::z_bound},
    {P::MOVE_DIR, &FighterActivity::move_direction},
    {P::FACING_DIR, &FighterActivity::facing},
    {P::NEW_FACING_DIR, &FighterActivity::next_facing},
    {P::HITBLOCKER, &FighterActivity::hit_blocker},
    {P::PLYR_HIT_SIDE, &FighterActivity::hit_side},
    {P::INRING, &FighterActivity::ring_level},
    {P::GROUND_Y, &FighterActivity::ground_height},
    {P::PLYRNUM, &FighterActivity::roster_slot},
    {P::WRESTLERNUM, &FighterActivity::character},
    {P::PLYR_TYPE, &FighterActivity::control_type},
    {P::PLYR_SIDE, &FighterActivity::team},
    {P::PLYRMODE, &FighterActivity::mode},
    {P::ATTACK_MODE, &FighterActivity::attack_mode},
    {P::ATTACK_TYPE, &FighterActivity::attack_type},
    {P::ATTACK_TIME, &FighterActivity::attack_time},
    {P::PLYR_DIZZY, &FighterActivity::dizzy},
    {P::PLYR_DIZZY_CNT, &FighterActivity::dizzy_count},
};
static_assert(std::size(activity_fields) == static_cast<unsigned>(FighterWord::count));

template<class Word>
struct TrackField {
    uint32_t offset;
    Word FighterAnimationTrack::*member;
};

constexpr TrackField<uint16_t> track_words[] = {
    {0, &FighterAnimationTrack::mode}, {0x50, &FighterAnimationTrack::ticks},
};
constexpr TrackField<FighterLong> track_longs[] = {
    {0x10, &FighterAnimationTrack::script}, {0x30, &FighterAnimationTrack::cursor}, {0x60, &FighterAnimationTrack::frame},
};

constexpr uint16_t DroneState::*drone_words[] = {
    &DroneState::buttons, &DroneState::pressed_buttons, &DroneState::released_buttons,
    &DroneState::stick, &DroneState::pressed_stick, &DroneState::released_stick,
    &DroneState::charge_buttons, &DroneState::charge_ticks, &DroneState::delay, &DroneState::behavior,
    &DroneState::script_mode, &DroneState::seek_direction, &DroneState::seek_distance,
    &DroneState::skill, &DroneState::skill_variation,
};
constexpr uint32_t drone_word_offsets[] = {
    P::DRN_BUT, P::DRN_BUTDT, P::DRN_BUTUT, P::DRN_JOY, P::DRN_JOYDT, P::DRN_JOYUT,
    P::DRN_BUTCHRG, P::DRN_BUTCHRGDLY, P::DRN_DELAY, P::DRN_MODE, P::DRN_SPMODE,
    P::DRN_SEEKDIR, P::DRN_SEEKDIST, P::DRN_SKILL, P::DRN_SKILLRNDM,
};
static_assert(std::size(drone_words) == static_cast<unsigned>(DroneWord::count));
static_assert(std::size(drone_words) == std::size(drone_word_offsets));

FighterMotion *motion(gsp_t *c, uint32_t fighter)
{
    return c->camera_ram_base ? fighter_motion(c, fighter) : nullptr;
}

bool indexed_camera_position(gsp_t *c, FixedPosition table, uint32_t index)
{
    return c->camera_ram_base && table.x == c->camera_ram_base + 32 && index < CameraPositions::entries;
}

uint16_t &grapple_word(FighterLinks &links, unsigned index)
{
    return index < links.offset.size() ? links.offset[index] : links.image_offset[index - links.offset.size()];
}

} // namespace

DroneStateView drone_state(gsp_t *c, uint32_t fighter)
{
    if (c->camera_ram_base) {
        auto &m = *machine::machine_of(c);
        if (const auto *body = fighter_motion(m, fighter))
            return {c, fighter, &m.drones[body - m.fighter_motions.data()]};
    }
    return {c, fighter, nullptr};
}

uint32_t DroneStateView::word(DroneWord field) const
{
    const auto index = static_cast<unsigned>(field);
    if (state_ && cpu_->fs[0] == 16) {
        const auto value = state_->*drone_words[index];
        return cpu_->fe[0] ? gsp_sext(value, 16) : value;
    }
    return rd_word(cpu_, fighter_ + drone_word_offsets[index]);
}

void DroneStateView::set(DroneWord field, uint32_t value) const
{
    const auto index = static_cast<unsigned>(field);
    if (state_) state_->*drone_words[index] = static_cast<uint16_t>(value);
    else wr_word(cpu_, fighter_ + drone_word_offsets[index], value);
}

uint32_t DroneStateView::saved_command(DroneCursor cursor) const
{
    if (state_) return (cursor == DroneCursor::action ? state_->action : state_->charged_action).read();
    return rd_long(cpu_, fighter_ + (cursor == DroneCursor::action ? P::DRN_ACT_p : P::DRN_BUTCHRG_p));
}

void DroneStateView::set_command(DroneCursor cursor, uint32_t command) const
{
    if (state_) (cursor == DroneCursor::action ? state_->action : state_->charged_action).write(command);
    else wr_long(cpu_, fighter_ + (cursor == DroneCursor::action ? P::DRN_ACT_p : P::DRN_BUTCHRG_p), command);
}

void schedule_fighter_animation_exit(gsp_t *c, uint32_t fighter, FighterAnimationExit exit)
{
    auto &m = *machine::machine_of(c);
    const auto address = m.legacy_fighter_animation_exits[static_cast<unsigned>(exit)];
    if (auto *body = fighter_motion(m, fighter)) {
        m.fighter_animation_exits[body - m.fighter_motions.data()] = exit;
        body->activity.continuation.write(address);
        return;
    }
    wr_long(c, fighter + P::CODE_ADDR, address);
}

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

uint32_t fighter_target(gsp_t *c, uint32_t fighter, TargetField field)
{
    const auto index = static_cast<unsigned>(field);
    if (c->fs[0] == 16)
        if (const auto *body = motion(c, fighter)) {
            const auto word = body->links.nearest[index];
            return c->fe[0] ? gsp_sext(word, 16) : uint32_t(word);
        }
    return rd_word(c, fighter + target_fields[index]);
}

uint16_t fighter_target_slot_bits(gsp_t *c, uint32_t fighter)
{
    if (const auto *body = motion(c, fighter)) return body->links.nearest[static_cast<unsigned>(TargetField::slot)];
    return static_cast<uint16_t>(read_raw(c, fighter + P::CLOSEST_NUM, 16));
}

void set_fighter_target(gsp_t *c, uint32_t fighter, uint32_t distance, FixedPosition separation, uint32_t slot)
{
    const std::array<uint16_t, 5> fields{uint16_t(distance), uint16_t(separation.x), uint16_t(separation.y),
                                         uint16_t(separation.z), uint16_t(slot)};
    if (auto *body = motion(c, fighter)) {
        body->links.nearest = fields;
        return;
    }
    for (size_t i = 0; i < fields.size(); ++i) wr_word(c, fighter + target_fields[i], fields[i]);
}

uint32_t grapple_partner(gsp_t *c, uint32_t fighter)
{
    if (const auto *body = motion(c, fighter)) return body->links.partner.read();
    return rd_long(c, fighter + P::ATTACH_PROC);
}

uint32_t load_grapple_partner(gsp_t *c, uint32_t fighter)
{
    return c->fs[1] == 32 ? grapple_partner(c, fighter) : load_field(c, fighter + P::ATTACH_PROC, 1);
}

void set_grapple_partner(gsp_t *c, uint32_t fighter, uint32_t partner)
{
    if (auto *body = motion(c, fighter)) {
        body->links.partner.write(partner);
        return;
    }
    wr_long(c, fighter + P::ATTACH_PROC, partner);
}

uint32_t fighter_grapple_offset(gsp_t *c, uint32_t fighter, GrappleOffset offset)
{
    const auto index = static_cast<unsigned>(offset);
    if (c->fs[0] == 16)
        if (auto *body = motion(c, fighter)) {
            const auto word = grapple_word(body->links, index);
            return c->fe[0] ? gsp_sext(word, 16) : uint32_t(word);
        }
    return rd_word(c, fighter + grapple_fields[index]);
}

void set_fighter_grapple_offset(gsp_t *c, uint32_t fighter, GrappleOffset offset, uint32_t word)
{
    const auto index = static_cast<unsigned>(offset);
    if (auto *body = motion(c, fighter)) {
        grapple_word(body->links, index) = static_cast<uint16_t>(word);
        return;
    }
    wr_word(c, fighter + grapple_fields[index], word);
}

void set_grapple_xy(gsp_t *c, uint32_t fighter, bool image, uint32_t words)
{
    if (auto *body = motion(c, fighter)) {
        auto &offset = image ? body->links.image_offset : body->links.offset;
        offset[0] = static_cast<uint16_t>(words);
        offset[1] = static_cast<uint16_t>(words >> 16);
        return;
    }
    wr_long(c, fighter + (image ? P::ATTACHIMG_XOFF : P::ATTACH_XOFF), words);
}

uint32_t fighter_word(gsp_t *c, uint32_t fighter, FighterWord word)
{
    const auto &field = activity_fields[static_cast<unsigned>(word)];
    if (c->fs[0] == 16)
        if (const auto *body = motion(c, fighter)) {
            const auto value = body->activity.*field.member;
            return c->fe[0] ? gsp_sext(value, 16) : uint32_t(value);
        }
    return rd_word(c, fighter + field.offset);
}

uint32_t observe_fighter_word(gsp_t *c, uint32_t fighter, FighterWord word)
{
    const auto value = fighter_word(c, fighter, word);
    set_result_flags(c, value);
    return value;
}

void set_fighter_word(gsp_t *c, uint32_t fighter, FighterWord word, uint32_t value)
{
    const auto &field = activity_fields[static_cast<unsigned>(word)];
    if (auto *body = motion(c, fighter)) {
        body->activity.*field.member = static_cast<uint16_t>(value);
        return;
    }
    wr_word(c, fighter + field.offset, value);
}

AnimationTrackView animation_track_at(gsp_t *c, uint32_t fighter, uint32_t slot)
{
    const auto offset = slot - fighter;
    if (offset == P::ANIMODE || offset == P::ANIMODE2)
        if (auto *body = motion(c, fighter))
            return {c, slot, &body->animation.tracks[offset == P::ANIMODE2]};
    return {c, slot, nullptr};
}

AnimationTrackView fighter_track(gsp_t *c, uint32_t fighter, FighterTrack track)
{
    return animation_track_at(c, fighter, fighter + (track == FighterTrack::main ? P::ANIMODE : P::ANIMODE2));
}

uint32_t AnimationTrackView::read(TrackWord word) const
{
    const auto &field = track_words[static_cast<unsigned>(word)];
    if (track_ && cpu_->fs[0] == 16) {
        const auto value = track_->*field.member;
        return cpu_->fe[0] ? gsp_sext(value, 16) : uint32_t(value);
    }
    return rd_word(cpu_, slot_ + field.offset);
}

uint32_t AnimationTrackView::read(TrackLong word) const
{
    const auto &field = track_longs[static_cast<unsigned>(word)];
    return track_ ? (track_->*field.member).read() : rd_long(cpu_, slot_ + field.offset);
}

uint32_t AnimationTrackView::load(TrackLong word) const
{
    const auto &field = track_longs[static_cast<unsigned>(word)];
    return cpu_->fs[1] == 32 ? read(word) : load_field(cpu_, slot_ + field.offset, 1);
}

void AnimationTrackView::write(TrackWord word, uint32_t value) const
{
    const auto &field = track_words[static_cast<unsigned>(word)];
    if (track_) track_->*field.member = static_cast<uint16_t>(value);
    else wr_word(cpu_, slot_ + field.offset, value);
}

void AnimationTrackView::write(TrackLong word, uint32_t value) const
{
    const auto &field = track_longs[static_cast<unsigned>(word)];
    if (track_) (track_->*field.member).write(value);
    else wr_long(cpu_, slot_ + field.offset, value);
}

void AnimationTrackView::store(TrackLong word, uint32_t value) const
{
    const auto &field = track_longs[static_cast<unsigned>(word)];
    if (cpu_->fs[1] == 32) write(word, value);
    else store_field(cpu_, slot_ + field.offset, 1, value);
}

uint32_t fighter_animation_speed(gsp_t *c, uint32_t fighter)
{
    if (c->fs[0] == 16)
        if (const auto *body = motion(c, fighter))
            return c->fe[0] ? gsp_sext(body->animation.speed, 16) : uint32_t(body->animation.speed);
    return rd_word(c, fighter + P::ANI_SPEED);
}

void set_fighter_animation_speed(gsp_t *c, uint32_t fighter, uint32_t speed)
{
    if (auto *body = motion(c, fighter)) body->animation.speed = static_cast<uint16_t>(speed);
    else wr_word(c, fighter + P::ANI_SPEED, speed);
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

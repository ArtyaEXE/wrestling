#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

struct gsp;

namespace wwf::game {

struct FixedPosition {
    uint32_t x, y, z;
    FixedPosition operator+(FixedPosition other) const { return {x + other.x, y + other.y, z + other.z}; }
};

// The integer half is independently writable in the compatibility image.
struct SplitFixedPoint {
    uint16_t fraction, whole;
    uint32_t value() const { return fraction | (uint32_t(whole) << 16); }
};

struct MotionVector {
    SplitFixedPoint x, y, z;
    FixedPosition value() const { return {x.value(), y.value(), z.value()}; }
};

template<class Word> struct BoxOffsets {
    Word x, y, z, width, height, depth;
};

template<class Word> struct BoxBounds {
    Word x1, x2, y1, y2, z1, z2;
};

using BoxShape = BoxOffsets<uint32_t>;
using ContactBounds = BoxBounds<uint32_t>;

enum class TargetField : unsigned { distance, x, y, z, slot };
enum class GrappleOffset : unsigned { x, y, z, image_x, image_y, image_z };
enum class FighterAnimationExit : unsigned { enter_ring, climb_turnbuckle, run_after_throw, leave_ring };
inline constexpr std::array fighter_animation_exit_symbols{
    "__blk209#jump_in", "__blk185#climb", "__blk373#dorun_flung", "__blk204#climb"
};

enum class FighterWord : unsigned {
    roll_position, getup_time, allowed_directions, temporary_directions, x_bound, z_bound,
    move_direction, facing, next_facing, hit_blocker, hit_side, ring_level, ground_height,
    roster_slot, character, control_type, team, mode, attack_mode, attack_type, attack_time,
    dizzy, dizzy_count, count
};

// Some 32-bit values start on a 16-bit boundary in the historical image.
struct FighterLong {
    uint16_t low, high;
    uint32_t read() const { return low | (uint32_t(high) << 16); }
    void write(uint32_t value)
    {
        low = static_cast<uint16_t>(value);
        high = static_cast<uint16_t>(value >> 16);
    }
};

struct FighterLinks {
    std::array<uint16_t, 5> nearest;
    std::array<uint16_t, 3> offset;
    FighterLong partner;
    std::array<uint16_t, 3> image_offset;
};

struct FighterActivity {
    FighterLong continuation; // FWM3's CODE_ADDR projection
    uint16_t roll_position, getup_time, allowed_directions, temporary_directions, x_bound, z_bound;
    uint16_t move_direction, facing, next_facing;
    FighterLong last_attacker, hit_target, pinning_wrestler;
    uint16_t hit_blocker, hit_side, ring_level, ground_height, roster_slot, character, control_type, team, mode;
    uint16_t attack_mode, attack_type, attack_time, dizzy, dizzy_count;
};

struct FighterAnimationTrack {
    uint16_t mode;
    FighterLong script, cursor;
    uint16_t ticks;
    FighterLong frame;
};

struct FighterAnimation {
    uint16_t shadow, left_rope, right_rope, speed;
    std::array<FighterAnimationTrack, 2> tracks;
};

// Motion and collision data in a special process slot. This prefix has the
// same byte layout in FWM3, including the independently written 16-bit halves.
struct FighterMotion {
    MotionVector position;
    uint32_t priority;
    BoxOffsets<uint16_t> body;
    BoxBounds<uint16_t> contact;
    BoxOffsets<uint16_t> attack;
    std::array<uint16_t, 3> target_offset;
    MotionVector velocity;
    SplitFixedPoint gravity;
    uint16_t friction;
    FighterLinks links;
    FighterActivity activity;
    FighterAnimation animation;
    static constexpr size_t image_bytes = 0x660 / 8;
};

struct CameraPositions {
    static constexpr unsigned entries = 8; // mean followed by the seven roster slots
    std::array<uint32_t, entries> x, y, z;
    FixedPosition read(unsigned index) const { return {x[index], y[index], z[index]}; }
    void write(unsigned index, FixedPosition position)
    {
        x[index] = position.x;
        y[index] = position.y;
        z[index] = position.z;
    }
};

FixedPosition fighter_position(gsp *cpu, uint32_t fighter);
ContactBounds fighter_contact(gsp *cpu, uint32_t fighter);
BoxShape fighter_attack_shape(gsp *cpu, uint32_t fighter);
void store_fighter_contact(gsp *cpu, uint32_t fighter, ContactBounds bounds);
void store_fighter_axis(gsp *cpu, uint32_t fighter, bool z_axis, uint32_t whole);
uint32_t fighter_target(gsp *cpu, uint32_t fighter, TargetField field);
uint16_t fighter_target_slot_bits(gsp *cpu, uint32_t fighter);
void set_fighter_target(gsp *cpu, uint32_t fighter, uint32_t distance, FixedPosition separation, uint32_t slot);
uint32_t grapple_partner(gsp *cpu, uint32_t fighter);
uint32_t load_grapple_partner(gsp *cpu, uint32_t fighter);
void set_grapple_partner(gsp *cpu, uint32_t fighter, uint32_t partner);
uint32_t fighter_grapple_offset(gsp *cpu, uint32_t fighter, GrappleOffset offset);
void set_fighter_grapple_offset(gsp *cpu, uint32_t fighter, GrappleOffset offset, uint32_t word);
void set_grapple_xy(gsp *cpu, uint32_t fighter, bool image, uint32_t words);
uint32_t fighter_word(gsp *cpu, uint32_t fighter, FighterWord word);
uint32_t observe_fighter_word(gsp *cpu, uint32_t fighter, FighterWord word);
void set_fighter_word(gsp *cpu, uint32_t fighter, FighterWord word, uint32_t value);
void schedule_fighter_animation_exit(gsp *cpu, uint32_t fighter, FighterAnimationExit exit);

enum class FighterTrack : unsigned { main, secondary };
enum class TrackWord : unsigned { mode, ticks };
enum class TrackLong : unsigned { script, cursor, frame };

class AnimationTrackView {
public:
    uint32_t read(TrackWord word) const;
    uint32_t read(TrackLong word) const;
    uint32_t load(TrackLong word) const;
    void write(TrackWord word, uint32_t value) const;
    void write(TrackLong word, uint32_t value) const;
    void store(TrackLong word, uint32_t value) const;

private:
    friend AnimationTrackView animation_track_at(gsp *, uint32_t, uint32_t);
    AnimationTrackView(gsp *cpu, uint32_t slot, FighterAnimationTrack *track)
        : cpu_(cpu), slot_(slot), track_(track) {}

    gsp *cpu_;
    uint32_t slot_;
    FighterAnimationTrack *track_;
};

AnimationTrackView animation_track_at(gsp *cpu, uint32_t fighter, uint32_t slot);
AnimationTrackView fighter_track(gsp *cpu, uint32_t fighter, FighterTrack track);
uint32_t fighter_animation_speed(gsp *cpu, uint32_t fighter);
void set_fighter_animation_speed(gsp *cpu, uint32_t fighter, uint32_t speed);

FixedPosition camera_position(gsp *cpu, FixedPosition table, uint32_t slot);
void store_camera_position(gsp *cpu, FixedPosition table, uint32_t slot, FixedPosition position);

} // namespace wwf::game

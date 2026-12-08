// Match clock decisions and their effects on the timer, roster and digit objects.
#include "game/match_clock.h"
#include "game/training.h"
#include "game/mproc.h"
#include "game/cmos.h"
#include "game/ladder_match.h"
#include "game/life_data_state.h"
#include "game/objects.h"
#include "game/palette.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace match_clock {
Addresses A;
native::Probe p_tick("match_timer (C++): a tick"), p_count("match_timer (C++): counting"),
    p_dead("match_timer (C++): a team all dead"), p_new_dead("match_timer (C++): a team all dead: new"),
    p_called("match_timer (C++): the round called"), p_red("match_timer (C++): the digits turn red"),
    p_warn("match_timer (C++): warning sound"), p_rumble("match_timer (C++): a slower clock");
}

namespace {
using namespace match_clock;
using native::hit;
namespace D = eq::display;
namespace M = eq::mproc;
namespace G = eq::game;
constexpr uint32_t kFraction = 32, kTens = 0, kOnes = 16;
constexpr uint32_t kDigitDepth = 200;
constexpr uint32_t kDigitFlags = eq::sys::DMAWNZ | D::M_3D | D::M_SCRNREL;

uint32_t word(gsp_t *c, uint32_t address) { return read_raw(c, address, 16); }
uint32_t signed_word(gsp_t *c, uint32_t address) { return uint32_t(static_cast<int16_t>(word(c, address))); }
uint32_t digit_object(gsp_t *c, uint32_t slot, uint32_t offset) { return rd_long(c, slot + M::PDATA + offset); }

void digits_palette(gsp_t *c, uint32_t slot, uint32_t source)
{
    const auto palette = allocate_foreground_palette(c, source);
    for (const uint32_t offset : {32u, 0u}) wr_word(c, digit_object(c, slot, offset) + D::OPAL, palette);
}

bool count_down(gsp_t *c, uint32_t slot, uint32_t speed)
{
    if (rd_long(c, A.match_time) == 0x00090009u) {
        const bool final = eight_on_one(read_ladder_position(c));
        digits_palette(c, slot, final ? A.pal_yellow : A.pal_white);
    }
    const auto fraction = word(c, A.match_time + kFraction);
    wr_word(c, A.match_time + kFraction, fraction - speed);
    if (fraction >= speed) return true;

    const auto ones = signed_word(c, A.match_time + kOnes);
    if (ones) {
        wr_word(c, A.match_time + kOnes, ones - 1);
    } else {
        wr_word(c, A.match_time + kOnes, 9);
        wr_word(c, A.match_time + kTens, signed_word(c, A.match_time + kTens) - 1);
        if (!word(c, A.match_time + kTens)) {
            hit(p_red);
            digits_palette(c, slot, A.pal_red);
        }
    }
    const auto bcd = signed_word(c, A.match_time + kOnes) | (word(c, A.match_time + kTens) & 0xF) << 4;
    if (static_cast<int32_t>(bcd) > 0x10) return true;
    hit(p_warn);
    return play_task_sound(c, 10);
}

bool spawn_clock_task(gsp_t *c, uint32_t slot, uint32_t id, uint32_t wake, const ProcessLocals &locals)
{
    if (spawn_process(c, slot, id, wake, locals)) return true;
    return create_child_with_diagnostics(c, slot, id, wake, locals, 0).has_value();
}

bool team_dead(gsp_t *c, uint32_t slot, uint32_t live, ProcessLocals &locals)
{
    hit(p_dead);
    const auto now = signed_word(c, A.pcnt);
    if (now - signed_word(c, A.last_dead) != 1) {
        hit(p_new_dead);
        wr_word(c, A.pin_timeout, 5 * D::TSEC);
        const bool rumble = word(c, A.royal_rumble) != 0;
        const bool drones_down = rumble ? (live & 1) != 0
            : eight_on_one(read_ladder_position(c)) && (word(c, A.pstatus) & live) != 0;
        if (!drones_down || static_cast<int16_t>(word(c, A.wrestler_count)) <= 0) {
            wr_word(c, A.reduce_bog, 0);
            set_process_ticks(c, rd_long(c, A.crowd_process), 1);
        }
        locals.a9 = (live ^ 3) >> 1;
        if (!spawn_clock_task(c, slot, G::PINHIM_ANIM_PID, A.pin_prompt, locals)) return false;
    }
    wr_word(c, A.last_dead, now);
    const auto left = word(c, A.pin_timeout);
    if (!left) return true;
    if (left == 1) {
        hit(p_called);
        if (!spawn_clock_task(c, slot, G::ANNC_PID, A.announce_winner, locals)) return false;
    }
    wr_word(c, A.pin_timeout, left - 1);
    return true;
}

bool create_clock_digits(gsp_t *c, uint32_t slot, ProcessLocals &locals)
{
    wr_word(c, A.match_time + kTens, 9);
    wr_word(c, A.match_time + kOnes, 9);
    wr_word(c, A.match_time + kFraction, 0);
    const bool final = eight_on_one(read_ladder_position(c));
    const auto palette = final ? A.pal_yellow : A.pal_white;
    uint32_t offset = 32;
    for (const uint32_t x : {186u, 202u}) {
        const auto sprite = add_palette_sprite(c, slot, {A.digit_9, kDigitFlags, G::TYPTIMERDIGIT, x << 16, 21u << 16,
                                                        kDigitDepth, 0, 0}, palette);
        if (!sprite) return false;
        wr_long(c, slot + M::PDATA + offset, *sprite);
        locals.a8 = *sprite;
        offset = 0;
    }
    return true;
}

uint32_t clock_speed(gsp_t *c)
{
    auto setting = cabinet_adjustment(c, eq::audit::ADJSPEED);
    if (setting < 1 || setting > 5) setting = 3;
    auto speed = signed_word(c, A.timer_table + 16 * (setting - 1));
    const bool rumble = word(c, A.royal_rumble) != 0;
    const auto players = word(c, A.pstatus);
    const bool one_on_three = players != 0 && players != 3 && word(c, A.num_opps) == 3;
    if (rumble || one_on_three) {
        hit(p_rumble);
        speed = speed * 0xAAAAu >> 16;
        if (final_ladder_match(read_ladder_position(c)) || rumble) speed >>= 1;
    }
    return speed;
}
}

void bind_match_timer(const Symbols &s)
{
    bind_life_data(s);
    bind_sound_effects(s);
    bind_ladder_match(s);
    bind_process_lists(s);
    bind_object_lists(s);
    bind_image_change(s);
    A = {s("match_time"), s("HALT"), s("PCNT"), s("royal_rumble"), s("PSTATUS"), s("NUM_OPPS"), s("reduce_bog"),
         s("crowd_process"), s("wrestler_count"), s("digit_tbl"), s("timer_table"),
         s("__blk446#last_dead"), s("__blk446#pin_timeout"), s("PRCSLP"),
         s("pin_prompt"), s("announce_rnd_winner"), s("WGFS_W_P"), s("WGSF_Y_P"), s("WGSF_R_P"), s("WGSF20_9"),
         s("WRESTLE2::update_timer.after_change_image"), s("WRESTLE2::__blk446#ok2.after_change_image"),
         s("match_timer"), s("WRESTLE2::match_timer.wake"), s("WRESTLE2::__blk446.loop.wake")};
}

bool draw_clock_digits(gsp_t *c, uint32_t slot, unsigned caller_slots)
{
    auto draw = [&](uint32_t digit, uint32_t offset, uint32_t caller) {
        const auto image = rd_long(c, A.digit_tbl + 32 * signed_word(c, A.match_time + digit));
        return change_object_image(c, digit_object(c, slot, offset), image, caller, caller_slots);
    };
    return draw(kTens, 32, A.tens_return) && draw(kOnes, 0, A.ones_return);
}

bool refresh_clock_digits(gsp_t *c, uint32_t slot, uint32_t palette)
{
    if (!draw_clock_digits(c, slot, 3)) return false;
    digits_palette(c, slot, palette);
    return true;
}

std::optional<MatchClockStep> advance_match_clock(gsp_t *c, MatchClockWake phase, uint32_t slot, ProcessLocals locals)
{
    static native::Probe direct("match clock: resumed from task data");
    hit(direct);
    if (phase == MatchClockWake::start) {
        if (!create_clock_digits(c, slot, locals)) return std::nullopt;
        return MatchClockStep{2 * D::TSEC, A.wake_started, locals};
    }
    if (phase == MatchClockWake::set_speed) {
        locals.a10 = clock_speed(c);
        wr_word(c, A.last_dead, 0);
        wr_word(c, A.pin_timeout, 4 * D::TSEC);
    } else {
        hit(p_tick);
        if (!training_match() && !word(c, A.halt) && rd_long(c, A.match_time)) {
            const auto live = life_data_state::active_teams(c);
            if (live == 3) {
                hit(p_count);
                if (!count_down(c, slot, locals.a10) || !draw_clock_digits(c, slot, 1)) return std::nullopt;
                locals.a8 = digit_object(c, slot, 0);
            } else if (!team_dead(c, slot, live, locals)) {
                return std::nullopt;
            }
        }
    }
    return MatchClockStep{1, A.wake_tick, locals};
}

} // namespace wwf::game

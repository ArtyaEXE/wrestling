// The match clock (WRESTLE2.ASM match_timer), rewritten in plain C++.
//
// The process puts two digit objects on the screen and starts at 99; after two seconds it works out how fast the clock
// runs (the operator's speed setting, slower in the royal rumble, in 1 on 3 and in the final battle). Then every tick:
// while both teams have someone alive the clock counts down (the digits turn red at 0x, warning sounds under 15);
// when a team is all dead, the losers' side gets five seconds to be pinned (PIN HIM), then the round is called.
#include "game/cmos.h"
#include "game/lifebar.h"
#include "game/sound_effects.h"
#include "game/ladder_match.h"
#include "game/palette.h"
#include "game/mproc.h"
#include <string>
#include <tuple>

#include "game/game.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

constexpr uint32_t kTsec = 53;          // GAME.EQU: ticks a second
constexpr uint32_t kAdjSpeed = 25;      // ADJUST.EQU ADJSPEED: the clock speed, 1 (slowest) - 5 (fastest)
constexpr uint32_t kPinHimPid = 0x160;  // PINHIM_ANIM_PID
constexpr uint32_t kAnnouncePid = 0x12E;  // ANNC_PID
constexpr uint32_t kTimerDigitType = 0x130;  // TYPTIMERDIGIT
constexpr uint32_t kDigitDma = 0x8002 | 0x100 | 0x2000;  // DMAWNZ | M_3D | M_SCRNREL
constexpr uint32_t kOctrl = 0xF0, kOpal = 0x150;    // object fields: DMA control, palette
constexpr uint32_t kFraction = 0x20;  // match_time: tens, ones (10h), the fraction of a second (20h)

// Where things are (resolved once, at registration).
struct Addr {
    uint32_t match_time, halt, pcnt, royal_rumble, pstatus, num_opps, reduce_bog, crowd_process, wrestler_count,
        process_ptrs, digit_tbl, timer_table, last_dead, pin_timeout;
    uint32_t prcslp,
        pin_prompt, announce_winner;
    uint32_t pal_white, pal_yellow, pal_red, digit_9;
    uint32_t tens_return, ones_return;
    uint32_t start, wake_started, wake_tick;  // the process's entry and the two places it wakes at
} A;

using native::Probe;
using native::hit;
Probe p_tick("match_timer (C++): a tick"), p_count("match_timer (C++): counting"),
    p_dead("match_timer (C++): a team all dead"), p_new_dead("match_timer (C++): a team all dead: new"),
    p_called("match_timer (C++): the round called"), p_red("match_timer (C++): the digits turn red"),
    p_warn("match_timer (C++): warning sound"), p_rumble("match_timer (C++): a slower clock");


// The clock: tens (low word), ones (high word) of match_time, the fraction of a second after them.
uint32_t tens(gsp_t *c) { return rd_word(c, A.match_time); }
uint32_t ones(gsp_t *c) { return rd_word(c, A.match_time + 0x10); }

} // namespace

// Teams with a member alive (a zombie counts): bit 0 team 0, bit 1 team 1.
uint32_t live_teams(gsp_t *c)
{
    uint32_t bits = 0;
    for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) {
        const auto player = rd_long(c,A.process_ptrs + c->fs[1]*i);
        if (!player) continue;
        auto &last = c->r[A14];
        last = rd_word(c,player + eq::plyr::PLYRMODE);
        if (!gsp_sub(c,last,eq::plyr::MODE_DEAD,0)) {
            last = rd_word(c,player + eq::plyr::STATUS_FLAGS);
            if (!(last & eq::plyr::M_ZOMBIE)) continue;
            static Probe zombie("get_live_bits: dead wrestler with zombie flag");
            hit(zombie);
        }
        last = rd_word(c,player + eq::plyr::PLYR_SIDE);
        bits |= last ? 2u : 1u;
    }
    c->r[A0] = bits;
    set_result_flags(c,bits);
    return bits;
}

namespace {
// Both digit objects take palette `pal` (loaded into a slot first).
bool digits_palette(gsp_t *c, const Process &p, uint32_t pal)
{
    if (!call_cpp<get_foreground_palette>(c, {{A0, pal}})) return false;
    for (uint32_t off : {0x20u, 0u}) wr_word(c, p.data_long(off) + kOpal, c->r[A0]);
    return true;
}

} // namespace

// The digit images from the clock.
bool update_match_digits(gsp_t *c)
{
    const Process p(c);
    auto draw = [&](uint32_t digit, uint32_t offset, uint32_t caller) {
        c->r[A0] = rd_long(c,A.digit_tbl + 32*digit);
        c->r[A8] = p.data_long(offset);
        c->r[A1] = rd_word(c,c->r[A8] + kOctrl);
        gsp_push(c,caller); // A bad image records the respective tens or ones call site.
        if (!change_image(c)) return false;
        gsp_pop(c);
        return true;
    };
    return draw(tens(c),32,A.tens_return) && draw(ones(c),0,A.ones_return);
}

namespace {
// One tick of the clock at `speed` (the fraction of a second it takes away).
bool count_down(gsp_t *c, const Process &p, uint32_t speed)
{
    if (rd_long(c, A.match_time) == 0x00090009u)  // 99: the digits' own palette back
        if (!digits_palette(c, p, eight_on_one(c) ? A.pal_yellow : A.pal_white)) return false;
    const uint32_t fraction = rd_word(c, A.match_time + kFraction) & 0xFFFFu;
    wr_word(c, A.match_time + kFraction, fraction - speed);
    if (fraction >= speed) return true;  // the same second
    if (ones(c) != 0) {
        wr_word(c, A.match_time + 0x10, ones(c) - 1);
    } else {
        wr_word(c, A.match_time + 0x10, 9);
        wr_word(c, A.match_time, tens(c) - 1);
        if (tens(c) == 0) {
            hit(p_red);
            if (!digits_palette(c, p, A.pal_red)) return false;
        }
    }
    const int32_t bcd = static_cast<int32_t>(ones(c) | (tens(c) & 0xF) << 4);
    if (bcd <= 0x10) {  // 10 seconds left or less
        hit(p_warn);
        if (!call_cpp<play_sound_effect>(c, {{A0, 10}})) return false;
    }
    return true;
}

// A team all dead: five seconds for the pin, then the round goes to the live team.
bool team_dead(gsp_t *c, uint32_t live)
{
    hit(p_dead);
    const uint32_t pcnt = rd_word(c, A.pcnt);
    if (pcnt - rd_word(c, A.last_dead) - 1 != 0) {  // not the same condition as last tick: a new one
        hit(p_new_dead);
        wr_word(c, A.pin_timeout, 5 * kTsec);
        // the crowd wakes up and reduce_bog ends - in 8 on 1 / 8 on 2 only when the humans are down, or the drones
        // are and no more are coming
        bool wake_crowd = true;
        const bool rumble = rd_word(c, A.royal_rumble) != 0;
        const bool drones_down = rumble ? (live & 1) != 0
                                        : eight_on_one(c) && (rd_word(c, A.pstatus) & live) != 0;
        if (drones_down && static_cast<int32_t>(rd_word(c, A.wrestler_count)) >= 1) wake_crowd = false;
        if (wake_crowd) {
            wr_word(c, A.reduce_bog, 0);
            wr_word(c, rd_long(c, A.crowd_process) + Process::kPtime, 1);
        }
        c->r[A9] = (live ^ 3) >> 1;  // the dead team, for PIN HIM
        if (!create(c, kPinHimPid, A.pin_prompt)) return false;
    }
    wr_word(c, A.last_dead, rd_word(c, A.pcnt));
    const uint32_t left = rd_word(c, A.pin_timeout);
    if (left == 0) return true;  // the round is called already
    if (left - 1 == 0) {
        hit(p_called);
        if (!create(c, kAnnouncePid, A.announce_winner)) return false;
        wr_word(c, A.pin_timeout, 0);
    } else {
        wr_word(c, A.pin_timeout, left - 1);
    }
    return true;
}

// The process starts: 99 on the screen, two seconds' wait.
int start(gsp_t *c)
{
    const Process p(c);
    wr_word(c, A.match_time, 9);
    wr_word(c, A.match_time + 0x10, 9);
    wr_word(c, A.match_time + kFraction, 0);
    c->r[B0] = eight_on_one(c) ? A.pal_yellow : A.pal_white;
    const uint32_t pal = c->r[B0];
    if (!call_cpp<begin_palette_object>(c, {{A0, 186u << 16}, {A1, 21u << 16}, {A2, A.digit_9}, {A3, 200}, {A4, kDigitDma},
                               {A5, kTimerDigitType}, {A6, 0}, {A7, 0}}))
        return 1;
    c->r[B0] = pal;
    p.set_data_long(0x20, c->r[A8]);
    if (!call_cpp<begin_palette_object>(c, {{A0, 202u << 16}, {A1, 21u << 16}, {A2, A.digit_9}})) return 1;
    p.set_data_long(0, c->r[A8]);
    return sleep(c, A.prcslp, 2 * kTsec, A.wake_started);
}

// Two seconds later: the clock's speed (into A10, the process's local), then the ticks.
int started(gsp_t *c)
{
    if (!call_cpp<read_adjustment>(c, {{A0, kAdjSpeed}})) return 1;
    int32_t setting = static_cast<int32_t>(c->r[A0]);
    if (setting < 1 || setting > 5) setting = 3;
    uint32_t speed = rd_word(c, A.timer_table + 16 * static_cast<uint32_t>(setting - 1));
    const bool rumble = rd_word(c, A.royal_rumble) != 0;
    const uint32_t pstatus = rd_word(c, A.pstatus);
    if (rumble || (pstatus != 0 && pstatus != 3 && rd_word(c, A.num_opps) == 3)) {  // rumble, 1 on 3: 2/3
        hit(p_rumble);
        speed = speed * 0xAAAAu >> 16;
        if (final_ladder_match(c) || rumble) speed = static_cast<uint32_t>(static_cast<int32_t>(speed) >> 1);
    }
    c->r[A10] = speed;
    wr_word(c, A.last_dead, 0);
    wr_word(c, A.pin_timeout, 4 * kTsec);
    return sleep(c, A.prcslp, 1, A.wake_tick);
}

// A tick (A10: the clock's speed).
int tick(gsp_t *c)
{
    hit(p_tick);
    const Process p(c);
    if (rd_word(c, A.halt) == 0 && rd_long(c, A.match_time) != 0) {
        uint32_t live;
        { Frame roster(c); live = live_teams(c); }
        c->r[A3] = live;
        if (live == 3) {
            hit(p_count);
            if (!count_down(c, p, c->r[A10]) || !call_cpp<update_match_digits>(c)) return 1;
        } else if (!team_dead(c, live)) {
            return 1;
        }
    }
    return sleep(c, A.prcslp, 1, A.wake_tick);
}

}  // namespace

void bind_match_timer(const Symbols &s)
{
    bind_sound_effects(s);
    bind_ladder_match(s);
    bind_palette_allocation(s);
    bind_process_lists(s);
    bind_object_lists(s);
    bind_image_change(s);
    A = {s("match_time"), s("HALT"), s("PCNT"), s("royal_rumble"), s("PSTATUS"), s("NUM_OPPS"), s("reduce_bog"),
         s("crowd_process"), s("wrestler_count"), s("process_ptrs"), s("digit_tbl"), s("timer_table"),
         s("__blk446#last_dead"), s("__blk446#pin_timeout"),
         s("PRCSLP"),
         s("pin_prompt"), s("announce_rnd_winner"),
         s("WGFS_W_P"), s("WGSF_Y_P"), s("WGSF_R_P"), s("WGSF20_9"),
         s("WRESTLE2::update_timer.after_change_image"), s("WRESTLE2::__blk446#ok2.after_change_image"),
         s("match_timer"),s("WRESTLE2::match_timer.wake"),s("WRESTLE2::__blk446.loop.wake")};
}

bool register_match_timer(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_match_timer(s);
    const auto live = s("get_live_bits"), digits = s("update_timer");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(live, [](gsp_t *c){live_teams(c); return returns(c);},"get_live_bits") ||
        !gsp_native_register_entry(digits, [](gsp_t *c){return update_match_digits(c) ? returns(c) : 1;},"update_timer")) {
        error = "cannot register match clock roster and digits";
        return false;
    }
    for (const auto &[addr, fn, name] : {std::tuple{A.start, &start, "match_timer (C++)"},
                                         std::tuple{A.wake_started, &started, "match_timer (C++): started"},
                                         std::tuple{A.wake_tick, &tick, "match_timer (C++): tick"}})
        if (!gsp_native_register_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return true;
}

}  // namespace wwf::game

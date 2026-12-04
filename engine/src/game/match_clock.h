#pragma once
#include "game/mproc.h"

namespace wwf::game {
enum class MatchClockWake { start, set_speed, tick };
void bind_match_timer(const Symbols &s);
bool register_match_timer(const SymbolLookup &sym, std::string &error);

struct MatchClockStep {
    uint32_t ticks, wake;
    ProcessLocals locals;
};
std::optional<MatchClockStep> advance_match_clock(gsp_t *c, MatchClockWake phase, uint32_t slot, ProcessLocals locals);
bool draw_clock_digits(gsp_t *c, uint32_t slot, unsigned caller_slots);
bool refresh_clock_digits(gsp_t *c, uint32_t slot, uint32_t palette);
bool refresh_match_clock(gsp_t *c, uint32_t slot, uint32_t palette);

void bind_lifebar_depth(const Symbols &s);
void shift_lifebar_depth(gsp_t *c, bool start);
bool register_lifebar_depth(const SymbolLookup &sym, std::string &error);

namespace match_clock {
struct Addresses {
    uint32_t match_time, halt, pcnt, royal_rumble, pstatus, num_opps, reduce_bog, crowd_process, wrestler_count,
        digit_tbl, timer_table, last_dead, pin_timeout;
    uint32_t prcslp, pin_prompt, announce_winner;
    uint32_t pal_white, pal_yellow, pal_red, digit_9;
    uint32_t tens_return, ones_return;
    uint32_t start, wake_started, wake_tick;
};
struct DepthAddresses { uint32_t camera, threshold, last, objects, start, loop, sleeper; };
extern Addresses A;
extern DepthAddresses depth;
extern native::Probe p_tick, p_count, p_dead, p_new_dead, p_called, p_red, p_warn, p_rumble;
extern native::Probe forwarded, restored, steady, shifted;
}
}

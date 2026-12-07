// The game rewritten in plain C++ (docs/AUDIT.md 4): the layer between it and the machine that still runs the rest.
//
// Code here does what a routine of the original does, in its own way: no instruction blocks, no budget, no stopping
// half way. What must come out the same is the game's state (Core::game_hash, --trace-game: RAM without stacks and
// saved registers, the picture, palette, sound, CMOS), checked frame by frame against the original (tools/fastcheck.py
// --game, the natives_* tests). The game's data still lives in the machine's RAM, read and written through the
// helpers below; routines not rewritten yet are called synchronously (call), processes sleep and are created as the
// original's macros do (sleep, create). The registers of a process (A8-A11) are its locals, kept over a sleep.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <utility>

#include "cpu/gsp.h"
#include "game/execution.h"
#include "game/execution_state.h"
#include "game/native_entries.h"
#include "game/integer_math.h"
#include "game/process_frame.h"
#include "game/ram_access.h"
#include "native/interface.h"

namespace wwf::game {

using native::SymbolLookup;

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP, B0 };

// The arithmetic is independent of the machine. These adapters publish the
// output registers and condition flags still read by legacy code.
inline void store_random_product(gsp_t *c, uint32_t value, uint32_t factor)
{
    const auto product = unsigned_product(value, factor, c->fs[1]);
    c->r[A0] = static_cast<uint32_t>(product >> 32);
    c->r[A1] = static_cast<uint32_t>(product);
    c->z = product == 0;
}

inline uint32_t low_product(gsp_t *c, uint32_t value, uint32_t factor)
{
    const auto product = unsigned_product(value, factor, c->fs[1]);
    c->z = product == 0;
    return static_cast<uint32_t>(product);
}

inline uint32_t signed_quotient(gsp_t *c, uint32_t dividend, uint32_t divisor)
{
    const auto result = signed_quotient(dividend, divisor);
    c->v = result.overflow;
    if (!result.overflow) GSP_NZ(c, result.value);
    return result.value;
}

inline uint32_t unsigned_quotient(gsp_t *c, uint32_t dividend, uint32_t divisor)
{
    const auto result = unsigned_quotient(dividend, divisor);
    c->v = result.overflow;
    if (!result.overflow) c->z = result.value == 0;
    return result.value;
}

// Some synchronous callers and process wakes consume these result flags. Carry survives.
inline void set_result_flags(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
}

// Single-register saves use field 1, whose width can differ from a 32-bit call frame.
inline void save_register(gsp_t *c, uint32_t value)
{
    const auto sp = stack_pointer(c) - c->fs[1];
    set_stack_pointer(c, sp);
    store_field(c, sp, 1, value);
}
inline uint32_t restore_register(gsp_t *c)
{
    const auto sp = stack_pointer(c);
    const auto value = load_field(c, sp, 1);
    set_stack_pointer(c, sp + c->fs[1]);
    set_result_flags(c, value);
    return value;
}

inline uint32_t saved_register_value(const gsp_t *c, uint32_t value)
{
    return c->fe[1] ? gsp_sext(value, c->fs[1]) : gsp_zext(value, c->fs[1]);
}

// The process running now (A13) and its fields (MPROC.EQU).
struct Process {
    gsp_t *c;
    uint32_t base;
    static constexpr uint32_t kPtime = 0x30, kPdata = 0x100;
    explicit Process(gsp_t *cpu) : c(cpu), base(cpu->r[A13]) {}
    uint32_t data_long(uint32_t off) const { return rd_long(c, base + kPdata + off); }
    void set_data_long(uint32_t off, uint32_t v) const { wr_long(c, base + kPdata + off, v); }
};

// CALLA of a routine (original or native) that comes back: the registers given are set first; false if the machine
// stopped (a fault).
//
// `depth`: how many calls deep the original is there, counted from the process's own level (1: the process calls it).
// It matters: the game's random numbers mix in the stack pointer (UTIL.ASM RNDRNG and the like: ADD SP), so a
// routine must run with the stack as deep as in the original, also when the routines between are C++ now.
inline bool call(gsp_t *c, uint32_t addr, std::initializer_list<std::pair<int, uint32_t>> regs = {}, int depth = 1)
{
    for (const auto &[r, v] : regs) c->r[r] = v;
    const uint32_t frames = 32u * static_cast<uint32_t>(depth - 1);  // the return addresses of the levels between
    set_stack_pointer(c, stack_pointer(c) - frames);
    const bool ok = call_routine(c, addr);
    set_stack_pointer(c, stack_pointer(c) + frames);
    return ok;
}

// JRUC / JUMP lends the caller's return slot to a synchronous guest call at the same depth.
inline bool jump(gsp_t *c, uint32_t addr)
{
    const auto slot = stack_pointer(c), saved = rd_long(c, slot);
    const bool ok = call(c, addr, {}, 0);
    wr_long(c, slot, saved);
    if (!ok) set_stack_pointer(c, stack_pointer(c) + 32); // The faulting target has not popped its return.
    return ok;
}

// A direct call retains the original call depth for palette and diagnostic routines.
template<auto Routine, class... Args>
bool call_cpp(gsp_t *c, std::initializer_list<std::pair<int, uint32_t>> regs = {}, unsigned depth = 1, Args... args)
{
    for (auto [reg, value] : regs) c->r[reg] = value;
    const auto sp = stack_pointer(c);
    set_stack_pointer(c, sp - (depth - 1) * 32);
    push_word(c, kGspBack);
    const bool ok = Routine(c, args...);
    if (ok) set_stack_pointer(c, sp);
    return ok;
}
bool invoke_error_log(gsp_t *c, uint32_t errorlog, uint32_t caller, uint32_t code, int depth);
bool report_error_from(gsp_t *c, uint32_t errorlog, unsigned code, uint32_t caller);

// CALLERR passes the word above any saved registers and restores its two scratch registers.
inline bool report_error(gsp_t *c, uint32_t errorlog, unsigned code, unsigned saved = 0)
{
    return report_error_from(c, errorlog, code, load_field(c, stack_pointer(c) + saved * 32, 1));
}

// The stack frame of a call the C++ makes as a plain function call where the original CALLAs (or CALLRs): held while
// the rewritten routine runs, the routines it calls run as deep as in the original (see `depth` above).
struct Frame {
    gsp_t *c;
    explicit Frame(gsp_t *cpu) : c(cpu) { set_stack_pointer(c, stack_pointer(c) - 32); }
    ~Frame() { set_stack_pointer(c, stack_pointer(c) + 32); }
    Frame(const Frame &) = delete;
    Frame &operator=(const Frame &) = delete;
};

// A rewritten routine that the original's code still calls: registered at its address (gsp_native_register), its
// native entry ends with this - back to the caller, as RETS.
inline int returns(gsp_t *c)
{
    set_program_counter(c, pop_word(c));
    return 1;
}

// JSRP saves its return on A12. GETPC followed by ADDI also leaves arithmetic flags.
inline void push_process_return(gsp_t *c, uint32_t parent)
{
    c->r[A7] = gsp_add(c, parent - 0x60, 0x60, 0);
    c->r[A12] -= c->fs[1];
    store_field(c, c->r[A12], 1, c->r[A7]);
}

// The process sleeps `ticks` and wakes at `wake` (SLEEP / SLEEPK: a0 = ticks, CALLA PRCSLP). Ends the native entry:
// its return value.
bool publish_task_yield(gsp_t *c, TaskExit kind, uint32_t legacy_target, uint32_t wake = 0);
inline int sleep(gsp_t *c, uint32_t prcslp, uint32_t ticks, uint32_t wake)
{
    c->r[A0] = ticks;
    if (c->running_slice == GSP_DIRECT_TASK && publish_task_yield(c, TaskExit::sleep, prcslp, wake)) return 1;
    push_word(c, wake);
    set_program_counter(c, prcslp);
    return 1;
}

// SLOOP jumps to PRCLSP with its wake address in A7. No return address is pushed.
struct LoopSleep { uint32_t prclsp; };
inline int sleep(gsp_t *c, LoopSleep loop, uint32_t ticks, uint32_t wake)
{
    c->r[A0] = ticks;
    if (c->running_slice == GSP_DIRECT_TASK && publish_task_yield(c, TaskExit::loop_sleep, loop.prclsp, wake)) return 1;
    c->r[A7] = wake;
    set_program_counter(c, loop.prclsp);
    return 1;
}

// The process ends (DIE: JAUC SUCIDE). Ends the native entry: its return value.
inline int die(gsp_t *c, uint32_t sucide)
{
    if (c->running_slice == GSP_DIRECT_TASK && publish_task_yield(c, TaskExit::end, sucide)) return 1;
    set_program_counter(c, sucide);
    return 1;
}

// Rewritten routines the other files call (a plain call: the caller holds the original's stack Frame).
int start_credit_screen(gsp_t *c);
bool prepare_pixel_wipe(gsp_t *c);
void finish_pixel_wipe(gsp_t *c);
int begin_pixel_dissolve(gsp_t *c);
bool print_left_text(gsp_t *c, uint32_t string);
bool display_independent_choices(gsp_t *c);
int start_independent_choice(gsp_t *c);
int return_from_independent_choice(gsp_t *c, uint32_t parent);
bool create_ladder_chips(gsp_t *c);
bool setup_ladder_logos(gsp_t *c);
bool init_ladder_block_image(gsp_t *c);
bool get_ladder_palette_slot(gsp_t *c);
bool update_ladder_images(gsp_t *c);    // progress_screen.cpp
int close_ladder_from_scroll(gsp_t *c); // starts the sleeping close process
int finish_ladder_scroll(gsp_t *c);     // called after its last wake
bool setup_crowd_animation(gsp_t *c, uint32_t script);
int start_crowd_animation(gsp_t *c, CrowdExit exit, std::optional<uint32_t> argument = std::nullopt);
bool confine_attached_wrestlers(gsp_t *c);
bool confine_wrestler(gsp_t *c);
bool update_wrestler_bounds(gsp_t *c, uint32_t actor);
bool update_ring_out(gsp_t *c, uint32_t fighter);
void set_collision_boxes(gsp_t *c);  // collision.cpp
void overlap_collision(gsp_t *c);    // collision.cpp
void rebuild_collision_box(gsp_t *c, uint32_t fighter);
void separate_colliding_wrestler(gsp_t *c, uint32_t fighter);
bool check_collisions(gsp_t *c);     // hits.cpp
void scroll_world(gsp_t *c);         // camera.cpp
bool register_match_results(const SymbolLookup &sym, std::string &error);
bool register_game_loop(const SymbolLookup &sym, std::string &error);
bool register_sequence_handlers(const SymbolLookup &sym, std::string &error);  // sequence_handlers.cpp
bool animate_wrestler(gsp_t *c);     // anim.cpp (false: the machine stopped)
void update_getup_timer(gsp_t *c);
void wrestler_veladd(gsp_t *c);      // wrestler.cpp
void integrate_wrestler_velocity(gsp_t *c, uint32_t fighter);
bool animate_wrestler1(gsp_t *c);
bool animate_wrestler2(gsp_t *c);
enum class AnimationStart { restart, if_changed };
struct LeapHeight;
bool start_fighter_animation(gsp_t *c, uint32_t wrestler, uint32_t script, AnimationStart start,
                             LeapHeight *leap_height = nullptr, unsigned caller_slots = 1,
                             bool *carry = nullptr);
bool change_anim1(gsp_t *c);         // A0: the script
bool change_anim1a(gsp_t *c);
bool get_foreground_palette_answer(gsp_t *c, bool &answer);
bool change_anim1a_answer(gsp_t *c, bool &answer);
bool restart_animation_from_input_task(gsp_t *c, uint32_t fighter, uint32_t script);
bool change_anim2(gsp_t *c);
bool change_anim2a(gsp_t *c);
bool is_move_handler(uint32_t address);
bool run_move(gsp_t *c, uint32_t addr);  // strikes.cpp: a wrestler's handler or move at its own level
// The same, with the normal-exit carry the generated flow names (true = the routine's answer set it).
bool run_move_answer(gsp_t *c, uint32_t addr, bool &answer);
bool award_round_for_move(gsp_t *c, uint32_t award);
bool announce_move_reversal(gsp_t *c);
bool attach_move_puppet(gsp_t *c);
bool attach_move_puppet_answer(gsp_t *c, bool &answer);
bool check_move_link_health_answer(gsp_t *c);
bool restart_move_hit_animation(gsp_t *c, uint32_t scripts);
void check_move_link_health(gsp_t *c);
// leaves.cpp (WRESTLE / WRESTLE2 small routines; registers and flags as the original's).
void get_opp_process(gsp_t *c);
void get_opp_plyrmode(gsp_t *c);
uint32_t wrestler_process_at(gsp_t *c, uint32_t index);
uint32_t wrestler_at_slot(gsp_t *c, uint32_t address);
uint32_t load_wrestler_at_slot(gsp_t *c, uint32_t address);
uint32_t observe_wrestler_at_slot(gsp_t *c, uint32_t address);
void set_wrestler_at_slot(gsp_t *c, uint32_t address, uint32_t wrestler);
uint32_t opponent_process(gsp_t *c, uint32_t fighter);
uint32_t opponent_mode(gsp_t *c, uint32_t fighter);
bool moving_away_from_opponent(gsp_t *c, uint32_t fighter);
void get_process_ptr(gsp_t *c);
uint32_t read_process_ptr(gsp_t *c, uint32_t player);
void get_punch_dtime(gsp_t *c);
void get_start_cur(gsp_t *c);
void get_start_down(gsp_t *c);
void get_but_val_cur(gsp_t *c);
void get_but_val_down(gsp_t *c);
void get_stick_val_cur(gsp_t *c);
void get_stick_val_down(gsp_t *c);
void get_stick_val_up(gsp_t *c);
void wres_get_but_val_down(gsp_t *c);
void wres_get_stick_val_down(gsp_t *c);
void wres_get_stick_val_up(gsp_t *c);
void calc_line_x(gsp_t *c);
void get_rope_x(gsp_t *c);
void calc_ground_y(gsp_t *c);
void update_wrestler_ground(gsp_t *c, uint32_t fighter);
void set_wrestler_xflip(gsp_t *c);
bool set_wrestler_xflip_answer(gsp_t *c, bool &answer);
void is_a14_behind(gsp_t *c);
bool ck_ignore(gsp_t *c);  // true: the button is ignored, the original answer in the carry
void read_switches(gsp_t *c);
bool keep_attached(gsp_t *c);  // true: the flags still say attached (Z clear), as the original leaves them
bool follow_holder(gsp_t *c, uint32_t held);  // the same answer as a value
void update_held_wrestler(gsp_t *c, uint32_t holder);
// pins.cpp. Each answer is also its carry, for the callers that still run the original code.
bool ck_teammate_pin(gsp_t *c);  // a teammate has pinned
bool raisearm_check(gsp_t *c);   // raise the arm
bool can_pin(gsp_t *c);          // the pin was queued
bool try_queue_pin(gsp_t *c, uint32_t fighter);
// strikes.cpp move helpers. The answer the next test reads; the return value is the continuation.
bool roll_move_chance(gsp_t *c, bool &success);        // the threshold is above the roll
bool roll_move_chance(gsp_t *c);
bool check_move_eight_on_one(gsp_t *c, bool &answer);  // the ladder comparison's carry
bool check_move_eight_on_one(gsp_t *c);
// walk.cpp
void convert_facing(gsp_t *c);
void set_rotate_anim(gsp_t *c);
uint32_t rotate_fighter_toward(gsp_t *c, uint32_t fighter, uint32_t direction);
void set_velocities(gsp_t *c);
bool change_walk_anim(gsp_t *c);
bool execute_walk(gsp_t *c);
bool bounce_off_ropes(gsp_t *c);
// images.cpp
void get_mpart_offsets(gsp_t *c);
void get_mpart_xsize(gsp_t *c);
bool do_roll(gsp_t *c);
void tgt_ground(gsp_t *c);
bool set_target_offsets(gsp_t *c);  // returns the carry of the last address addition
void apply_target_area(gsp_t *c, uint32_t wrestler, uint32_t opponent, unsigned area);
void square_root(gsp_t *c);
uint32_t table_square_root(gsp_t *c, uint32_t value);
struct Symbols;
void bind_walk(const Symbols &s);
void bind_turnbuckle(const Symbols &s);
bool initialize_ring_lines(gsp_t *c, const Symbols &symbols);
bool pin_nearest(gsp_t *c);
bool choose_leap(gsp_t *c);
void bind_process_ptrs(const Symbols &s);
enum class Teammates { any, living };
void disable_hit_check(gsp_t *c);
void disable_hit_check(gsp_t *c, uint32_t fighter);
bool has_teammate(gsp_t *c, uint32_t wrestler, Teammates which);
void bind_random(const Symbols &s);
// RAND mixes the original stack address into the result. The offset includes the draw's return word.
uint32_t draw_zero_to(gsp_t *c, uint32_t maximum, uint32_t stack_offset_bits = 32);
bool roll_chance(gsp_t *c, uint32_t per_thousand);
uint32_t draw_signed_random(gsp_t *c, uint32_t magnitude, uint32_t stack_offset_bits = 32);
// DRONE.ASM rnd: the mask AND the stirred RAND (the condition flags are the AND's).
uint32_t draw_random_mask(gsp_t *c, uint32_t mask, uint32_t stack_offset_bits = 32);
void bind_image_change(const Symbols &s);
void bind_pins(const Symbols &s);
void bind_roll(const Symbols &s);
void bind_animation_geometry(const Symbols &s);
void bind_ground_height(const Symbols &s);
void bind_rope_edges(const Symbols &s);
bool change_image(gsp_t *c);
// secret.cpp
void bind_secret_moves(const Symbols &s);
bool check_secret_moves(gsp_t *c);

// Symbols at registration: every name must be there.
struct Symbols {
    const SymbolLookup &sym;
    std::string &error;
    uint32_t operator()(const char *name) const { return native::need(sym, name, error); }
};

void bind_wrestler_bounds(const Symbols &s);
void bind_switch_events(const Symbols &s);
bool drain_switch_events(gsp_t *c);

}  // namespace wwf::game

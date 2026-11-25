// Native replacements of routines of the original game.
//
// Each replacement is registered at the routine's address (from the symbol table) and runs instead of the
// translated original whenever the routine is entered (gsp.h GSP_NATIVE). During the transition a replacement keeps the
// original's calling convention exactly: arguments and results in the registers the ASM uses, the flags its callers
// test, its stack and memory side effects, and the instruction budget it charges (so the machine state stays byte
// for byte the same as with the original code, which the natives_* tests check).
#pragma once
#include "video/screen.h"
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>

extern "C" {
#include "cpu/gsp.h"
}

namespace wwf::game {
bool moves_has(uint32_t addr);  // src/game/strikes.cpp: a chain or move the C++ runs
}

namespace wwf::native {

// Registration of old native code at an address the rewritten C++ (src/game) may have taken already: then nothing.
inline int register_unless_taken(uint32_t addr, int32_t max_insns, gsp_native_fn fn, const char *name)
{
    return gsp_native_find(addr) ? 1 : gsp_native_register(addr, max_insns, fn, name);
}

using SymbolLookup = std::function<uint32_t(const char *name)>;  // 0 if unknown

struct Registration {
    const char *label;     // the routine's label in the original source
    int32_t max_insns;     // instructions on its longest path (see gsp.h)
    gsp_native_fn fn;
};

// Registers every replacement. Returns false (with a message) if a label or data symbol is missing.
bool register_all(const SymbolLookup &sym, std::string &error);

// One line per replacement: label, native runs, declined (original ran).
std::string report(uint64_t executed = 0);  // executed: all instructions run (gsp_t::executed)

// ---- coverage probes ---------------------------------------------------------------------------------------------
// A Probe at namespace scope names a branch of native code ("adjust_health/combo"); hit(p) counts it. All probes
// exist from program start, so report() lists the ones no session reached too: those branches have not been
// compared with the original yet.
struct Probe {
    const char *name;
    uint64_t hits = 0;
    Probe *next;
    explicit Probe(const char *n);
};
inline void hit(Probe &p) { p.hits++; }

// ---- helpers: the original's common instructions, with the same flags --------------------------------------------

// The instructions of the original path that the native code stands for (see gsp.h: GSP_ENTER charges per block).
// Instructions of the original that native code stood for (charge / enter): the native share of what ran.
extern uint64_t native_insns;
inline void charge(gsp_t *c, int32_t n)
{
    c->budget -= n;
    native_insns += (uint64_t)n;
}

// ---- handing over to the original ----------------------------------------------------------------------------------
// Native code mirrors the original's blocks (the `case` entries in gen/c, each with GSP_ENTER(c, addr, n)). The first
// block is checked by GSP_NATIVE itself (register with max_insns 1), so the function charges it with charge(). Every
// further block starts with ENTER(c, addr, n): where the original would stop at that block (time slice used up, or an
// interrupt waiting) the native code stops there too and the ORIGINAL code goes on from that block later. That is
// exact as long as registers and memory at each block boundary are the original's, which is the rule anyway.
// Checking (WWF_BLK_CHECK=blocks.txt of the generated code): every block native code enters or charges must be a
// block of the generated code with that instruction count; mismatches are logged (native.cpp).
extern bool blk_checking;
void blk_check(uint32_t block, int32_t n, uint32_t pc);
inline bool enter(gsp_t *c, uint32_t block, int32_t n)
{
    if (blk_checking) blk_check(block, n, c->pc);
    if (c->budget <= 0 || gsp_irq_ready(c)) {
        c->pc = block;
        return false;
    }
    c->budget -= n;
    native_insns += (uint64_t)n;
    return true;
}
#define ENTER(c, block, n)                                   \
    do {                                                     \
        if (!::wwf::native::enter((c), (block), (n))) return 1; \
    } while (0)

// Block entry with the first block's rule built in, for code written as `if (!blk(addr, n)) return ...;`:
//  - the native entry of a routine (first = true): GSP_NATIVE checked the first block, it is only charged;
//  - a routine called from native code (first = false, see call_leaf): every block is ENTERed.
// A false return means the original goes on from that block (pc is set).
extern Probe p_native_stopped;
struct Blocks {
    gsp_t *c;
    bool first = true;
    bool operator()(uint32_t addr, int32_t n)
    {
        if (first) {
            first = false;
            if (blk_checking) blk_check(addr, n, c->pc);
            charge(c, n);
            return true;
        }
        if (enter(c, addr, n)) return true;
        hit(p_native_stopped);
        return false;
    }
};

// A native routine body: runs from its entry block to its RETS (c->pc = the popped return address); false if it
// stopped at a block.
using LeafFn = bool (*)(gsp_t *c, Blocks &blk);

// CALLA of a native routine from native code: the return address is pushed and the routine runs right here. True:
// it returned (pc = return_addr, which the caller now ENTERs as its next block). False: it stopped at one of its
// blocks; the original finishes it and returns to return_addr - the caller must give up at once.
inline bool call_leaf(gsp_t *c, uint32_t return_addr, LeafFn body)
{
    gsp_push(c, return_addr);
    Blocks blk{c, false};
    return body(c, blk);
}

// CALLA from native code into a routine that is still the original's: the return address goes on the stack and the
// routine runs; what follows the call runs at return_addr, either as the original or as a native continuation
// registered at that address (natives.txt lists it as 0x...). The native function returns this value.
inline int call_original(gsp_t *c, uint32_t target, uint32_t return_addr)
{
    gsp_push(c, return_addr);
    c->pc = target;
    return 1;
}

// The rest of the routine is not native (yet): the original goes on from `block` (its GSP_ENTER charges it).
inline int continue_original(gsp_t *c, uint32_t block)
{
    c->pc = block;
    return 1;
}

// MOVE to a register (from memory or a register): N and Z from the value, V cleared, C kept.
inline uint32_t mov(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}
// MOVE *addr,Rd using field size/extension `field` (0 or 1; field 1 is the game's 32-bit .L moves).
inline uint32_t mov_ld(gsp_t *c, uint32_t addr, int field) { return mov(c, gsp_ld(c, addr, field)); }

// Leaf bodies: `LEAF_BLK(addr, n);` gives up (returns false) where the original would stop.
#define LEAF_BLK(addr, n)     if (!blk((addr), (n))) return false
// RETS at the end of a leaf body.
inline void leaf_rets(gsp_t *c) { c->pc = gsp_pop(c); }
// The hooked entry of a leaf: GSP_NATIVE checked its first block.
template <LeafFn F>
int leaf_entry(gsp_t *c)
{
    Blocks blk{c};
    F(c, blk);
    return 1;
}
struct LeafReg {
    const char *label;  // checked against the symbol table: the native code is written for that address
    uint32_t addr;
    gsp_native_fn fn;
};
// Registers leaf entries (max_insns 1); false with a message if a label is elsewhere or registration fails.
bool register_leaves(const SymbolLookup &sym, std::string &error, std::initializer_list<LeafReg> leaves);

// TRAP 1 from native code (a DMA queue starting the blitter, display.cpp): the trap and the DMA interrupt run at once
// in native code. True: back from its RETI at return_pc (ENTER that next). False: it stopped inside; give up.
bool dma_trap(gsp_t *c, Blocks &blk, uint32_t return_pc);

// The display interrupt taken by the engine at its line (core_machine.cpp run_frame): the CPU is as right after the
// trap (return pc and ST pushed, interrupts off, pc = DIRQ); the native DIRQ runs at once. True: it reached its RETI;
// false: it stopped at a block or called the original (the core goes on from pc).
bool dirq_take(gsp_t *c);

// The engine's DMA (set by core_machine.cpp): the DMA interrupt hands each queue entry - the 12 register words from
// DMAOFFST to DMASCALEY - straight to it instead of writing the board's registers. Null: through the registers.
using DmaDrawFn = void (*)(void *user, const uint16_t regs[12]);
void set_dma_draw(DmaDrawFn fn, void *user);
// The engine's screen (set by core_machine.cpp; null without one): the display interrupt shows and erases its pages,
// the palette transfer fills its color RAM.
void set_screen(video::Screen *s);
video::Screen *screen();
// The board's input words (active low) as the engine gives them (set by core_machine.cpp; null: the board's registers):
// the player switches, the coins / starts / test, the player switches 2, the dip switches. The game reads each through a
// pointer variable (_switch_addr...: the address depends on the board's I/O map); natives keep reading the pointer.
// Also the beam's position the engine's frame is at (HCOUNT, VCOUNT): the game stirs its random numbers with it.
enum InputWord { kInSwitch = 0, kInCoins = 1, kInSwitch2 = 2, kInDip = 3, kInHcount = 4, kInVcount = 5 };
using InputWordFn = uint16_t (*)(void *user, int which, uint32_t board_addr);
void set_input_words(InputWordFn fn, void *user);
// MOVE *Rs,Rd (field 0) of the input word `which` at board_addr: the engine's word, extended as the field is, N/Z set.
uint32_t in_word(gsp_t *c, int which, uint32_t board_addr);

// Stack moves of the original: MOVE Rs,-*SP,1 and MOVE *SP+,Rd,1 (the latter sets N/Z, clears V).
inline void push_l(gsp_t *c, uint32_t v)
{
    c->r[GSP_SP] -= c->fs[1];
    gsp_st(c, c->r[GSP_SP], 1, v);
}
inline uint32_t pop_l(gsp_t *c)
{
    const uint32_t v = gsp_ld(c, c->r[GSP_SP], 1);
    c->r[GSP_SP] += c->fs[1];
    return mov(c, v);
}
// ABS Rd: N from the operand, Z from the result, V on 0x80000000.
inline uint32_t abs_(gsp_t *c, uint32_t t)
{
    c->n = (uint8_t)(t >> 31);
    const uint32_t r = (t >> 31) ? 0u - t : t;
    c->z = r == 0;
    c->v = t == 0x80000000u;
    return r;
}
// Signed conditions after CMP/SUB (the jump instructions of the original).
inline bool is_gt(const gsp_t *c) { return !(c->n ^ c->v) && !c->z; }
inline bool is_ge(const gsp_t *c) { return !(c->n ^ c->v); }
inline bool is_lt(const gsp_t *c) { return c->n ^ c->v; }
inline bool is_le(const gsp_t *c) { return (c->n ^ c->v) || c->z; }
inline bool is_p(const gsp_t *c) { return !c->n && !c->z; }  // JRP

// MMTM SP,... / MMFM SP,... for a list of registers, in the order the generated code uses.
inline void push_regs(gsp_t *c, std::initializer_list<int> regs)
{
    for (int r : regs) {
        c->r[GSP_SP] -= 32;
        gsp_wr(c, c->r[GSP_SP], 32, c->r[r]);
    }
}
inline void pop_regs(gsp_t *c, std::initializer_list<int> regs)
{
    for (int r : regs) {
        c->r[r] = gsp_rd(c, c->r[GSP_SP], 32);
        c->r[GSP_SP] += 32;
    }
}

// A label's address, or 0 with a message.
inline uint32_t need(const SymbolLookup &sym, const char *name, std::string &error)
{
    const uint32_t a = sym(name);
    if (!a && error.empty()) error = std::string("symbol not found: ") + name;
    return a;
}

// ---- per-module registration (src/native/<module>.cpp) ----
bool register_lifebar(const SymbolLookup &sym, std::string &error);
bool register_progress(const SymbolLookup &sym, std::string &error);
bool register_wrestle(const SymbolLookup &sym, std::string &error);
bool register_collis(const SymbolLookup &sym, std::string &error);
bool register_mproc(const SymbolLookup &sym, std::string &error);
bool register_crowd(const SymbolLookup &sym, std::string &error);
bool register_bakgnd(const SymbolLookup &sym, std::string &error);
bool register_meters(const SymbolLookup &sym, std::string &error);
bool register_timer(const SymbolLookup &sym, std::string &error);
bool register_getup_meter(const SymbolLookup &sym, std::string &error);
bool register_game_loop(const SymbolLookup &sym, std::string &error);
bool register_particles(const SymbolLookup &sym, std::string &error);
bool register_pal(const SymbolLookup &sym, std::string &error);
bool register_objects(const SymbolLookup &sym, std::string &error);
bool register_shaker(const SymbolLookup &sym, std::string &error);
bool register_waits(const SymbolLookup &sym, std::string &error);
bool register_cmos(const SymbolLookup &sym, std::string &error);
bool register_dirq(const SymbolLookup &sym, std::string &error);
bool register_select(const SymbolLookup &sym, std::string &error);
bool register_progress_screen(const SymbolLookup &sym, std::string &error);
bool register_watchers(const SymbolLookup &sym, std::string &error);
bool register_idle_loops(const SymbolLookup &sym, std::string &error);
bool register_util_misc(const SymbolLookup &sym, std::string &error);
bool register_movers(const SymbolLookup &sym, std::string &error);
bool register_secret_actions(const SymbolLookup &sym, std::string &error);
bool register_rets_blocks(const SymbolLookup &sym, std::string &error);
bool register_screen_fx(const SymbolLookup &sym, std::string &error);
bool pal_transfer_leaf(gsp_t *c, Blocks &blk);  // PAL: the queued palettes into color RAM
bool pal_getf_leaf(gsp_t *c, Blocks &blk);  // PAL: a0 = palette -> a0 = its color map (native when loaded)
bool register_snd_update(const SymbolLookup &sym, std::string &error);
bool register_misc_procs(const SymbolLookup &sym, std::string &error);
bool register_display(const SymbolLookup &sym, std::string &error);
bool register_ropes(const SymbolLookup &sym, std::string &error);
bool register_anim_draw(const SymbolLookup &sym, std::string &error);
bool register_sound(const SymbolLookup &sym, std::string &error);
// holds.cpp: DOINK bozo_check (leaf: C=1 a reversal).
bool bozo_check(gsp_t *c, Blocks &blk);
bool register_holds(const SymbolLookup &sym, std::string &error);
bool register_strikes(const SymbolLookup &sym, std::string &error);  // round_award

// Leaf routines that are native (src/native/wrestle.cpp), for call_leaf. Registers in and out as the original.
bool calc_line_x(gsp_t *c, Blocks &blk);         // WRESTLE: a6 = vertical line table, a13 = object -> a0 = x (0: none)
bool get_rope_x(gsp_t *c, Blocks &blk);          // WRESTLE: a13 -> a0 = x of the nearer side rope
bool get_mpart_offsets(gsp_t *c, Blocks &blk);   // WRESTLE2: a0 = multi-part image -> a0 = max y:x offsets
bool get_mpart_xsize(gsp_t *c, Blocks &blk);     // WRESTLE2: a0 = multi-part image -> a0 = x size
bool do_roll(gsp_t *c, Blocks &blk);             // WRESTLE2: a13 rolls on the mat; Z set if he doesn't
bool tgt_ground(gsp_t *c, Blocks &blk);          // WRESTLE2: TGT_YOFF = 0
bool set_target_offsets(gsp_t *c, Blocks &blk);  // TABLES: a0 = target area, a11 = target -> a13's TGT_*OFF
bool square_root(gsp_t *c, Blocks &blk);         // SQUARE: a0 -> a0 = its square root
bool get_opp_process(gsp_t *c, Blocks &blk);     // WRESTLE: a13 -> a0 = closest opponent's process
bool ck_teammate_pin(gsp_t *c, Blocks &blk);       // WRESTLE2: C=1 a teammate has pinned
bool raisearm_check(gsp_t *c, Blocks &blk);        // WRESTLE2: C=1 all opponents down: raise the arm
bool can_pin(gsp_t *c, Blocks &blk);               // WRESTLE2: C=1 pin the closest (and mark him pinned)
bool execute_walk(gsp_t *c, Blocks &blk);          // WRESTLE: walk by MOVE_DIR (velocities, animations)
bool convert_facing(gsp_t *c, Blocks &blk);        // WRESTLE: a0 = facing bits -> 0-7
bool ck_ignore(gsp_t *c, Blocks &blk);             // WRESTLE: C=1 if he moves away from his facing (ignore the button)
bool keep_attached(gsp_t *c, Blocks &blk);         // WRESTLE: a13 slave follows its master; Z=1 not attached
bool master_keep_attached(gsp_t *c, Blocks &blk);  // WRESTLE: a13 master moves its slave; Z=1 not attached
bool get_opp_plyrmode(gsp_t *c, Blocks &blk);    // WRESTLE: a13 -> a0 = closest opponent's PLYRMODE
bool get_process_ptr(gsp_t *c, Blocks &blk);     // WRESTLE: a1 = wrestler number -> a0 = process
bool get_punch_dtime(gsp_t *c, Blocks &blk);     // WRESTLE: a0 = player -> a0 = ticks since punch
bool get_but_val_cur(gsp_t *c, Blocks &blk);     // WRESTLE2: a0 = player -> a0 = buttons held
bool get_but_val_down(gsp_t *c, Blocks &blk);    // WRESTLE2: a0 = player -> a0 = buttons pressed
bool get_stick_val_cur(gsp_t *c, Blocks &blk);   // WRESTLE2: a0 = player -> a0 = stick held
bool get_stick_val_down(gsp_t *c, Blocks &blk);  // WRESTLE2: a0 = player -> a0 = stick pressed
bool get_stick_val_up(gsp_t *c, Blocks &blk);    // WRESTLE2: a0 = player -> a0 = stick released
bool wres_get_but_val_down(gsp_t *c, Blocks &blk);    // WRESTLE2: a0 = wrestler -> buttons pressed (human/drone)
bool wres_get_stick_val_down(gsp_t *c, Blocks &blk);  // WRESTLE2: a0 = wrestler -> stick pressed
bool wres_get_stick_val_up(gsp_t *c, Blocks &blk);    // WRESTLE2: a0 = wrestler -> stick released
bool update_joystat(gsp_t *c, Blocks &blk);           // WRESTLE: the joystick history for the secret moves
bool calc_ground_y(gsp_t *c, Blocks &blk);       // WRESTLE2: a13's GROUND_Y, INRING, priority
bool wrestler_veladd(gsp_t *c, Blocks &blk);     // WRESTLE2: one tick of a13's motion and gravity
bool read_switches(gsp_t *c, Blocks &blk);       // WRESTLE2: every wrestler's controls into his process
bool overlap_collision(gsp_t *c, Blocks &blk);   // COLLIS: push a13 out of a wrestler he walked into
bool change_image(gsp_t *c, Blocks &blk);        // WRESTLE: a8 shows image a0 with control a1
bool keep_onscreen(gsp_t *c, Blocks &blk);       // WRESTLE2: 2 players: neither walks out of the view
bool check_collisions(gsp_t *c, Blocks &blk);    // COLLIS: the tick's hit checks (hits: the original's)
bool scroll_world(gsp_t *c, Blocks &blk);        // WRESTLE2: the camera follows the fight
bool check_secret_moves(gsp_t *c, Blocks &blk);  // WRESTLE: a13's joystick history against his secret moves
bool climb_turnbuckle(gsp_t *c, Blocks &blk);    // WRESTLE2: a0 = stick: start climbing a corner? (carry)
bool bounce_off_ropes(gsp_t *c, Blocks &blk);    // WRESTLE: a runner bounces off the rope ahead
bool getprc(gsp_t *c, Blocks &blk);              // MPROC: GETPRC (ropes.cpp): a1 = id, a7 = wake -> a0 = the process
bool rndrng0(gsp_t *c, Blocks &blk);             // UTIL: a0 = range -> a0 = random 0..range
bool check_combo_go(gsp_t *c, Blocks &blk);
// ANIM (src/game/anim.cpp), call_leaf-able: the whole call runs (the return comes now).
bool animate_wrestler1(gsp_t *c, Blocks &blk);   // a13's first animation
bool animate_wrestler2(gsp_t *c, Blocks &blk);   // a13's second animation
bool change_anim1(gsp_t *c, Blocks &blk);        // a13, a0 = script: switch unless it is the one running
bool change_anim1a(gsp_t *c, Blocks &blk);       // a13, a0 = script: switch and run its first tick
bool change_anim2(gsp_t *c, Blocks &blk);
bool change_anim2a(gsp_t *c, Blocks &blk);
// DCSSOUND (sound.cpp)
bool find_and_kill_endless(gsp_t *c, Blocks &blk);  // DCSSOUND: stop the endless sound (registers kept)
bool announcer_sound(gsp_t *c, Blocks &blk);   // DCSSOUND: a0 = announcer call
bool triple_sound(gsp_t *c, Blocks &blk);        // a0 = sound -> carry: sent
bool table_sound(gsp_t *c, Blocks &blk);         // a0 = sound or random table (bit 12)
bool block_woosh(gsp_t *c, Blocks &blk);         // the block sound      // LIFEBAR: a8 -> flags of (his combo meter - what a combo needs)
bool set_collision_boxes(gsp_t *c, Blocks &blk); // COLLIS: a13's collision box from its image and mode

// PROGRESS.ASM is_8_on_1 called from native code: CALLA (return address pushed), the routine, RETS. Returns the carry
// it sets (1: the current battle is the 8-on-1 final), or -1 if it stopped at one of its blocks (see ENTER): then the
// original goes on from there and returns to return_addr, and the caller must return 1 at once. Leaves a14 and the
// flags as the original.
int call_is_8_on_1(gsp_t *c, uint32_t return_addr);

}  // namespace wwf::native

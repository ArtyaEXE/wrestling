/*
 * The engine's TMS34010 (GSP) runtime, for the game code our translator generates (tools/xlat/xgen.py) and for the
 * native code (src/native), written for the engine (docs/TRANSLATOR.md). GSP_NATIVE sets pc to the entry before the
 * native function runs (it may be reached by a goto, where pc is still the last jump's).
 *
 * Registers: A0-A14 = r[0..14], SP = r[15] (both files), B0-B14 = r[16..30]. Memory is bit-addressed. Each module of the
 * generated code is a function with a switch on c->pc; a block starts with GSP_ENTER (the instruction budget, a pending
 * interrupt) and, where native code may take over, GSP_NATIVE.
 */
#ifndef WWF_MACHINE_GSP_H
#define WWF_MACHINE_GSP_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GSP_SP 15
#define GSP_B(n) (16 + (n))

/* INTENB / INTPEND bits */
#define GSP_INT_X1 (1u << 1)
#define GSP_INT_X2 (1u << 2)
#define GSP_INT_HI (1u << 9)
#define GSP_INT_DI (1u << 10)
#define GSP_INT_WV (1u << 11)

/* status register bits kept in st_rest */
#define GSP_ST_IE (1u << 21)
#define GSP_ST_PBX (1u << 25)

struct gsp_hw;
typedef struct gsp_call_profile {
    void *user;
    void (*record)(void *user, uint32_t address);
} gsp_call_profile;

typedef enum gsp_slice {
    GSP_SYNC_CALL, GSP_FRAME_SLICE, GSP_DIRECT_TASK
} gsp_slice;

typedef struct gsp {
    uint32_t r[32];
    uint32_t pc;
    uint8_t n, c, z, v;       /* flags, 0 or 1 */
    uint8_t fs[2];            /* field sizes 1..32 */
    uint8_t fe[2];            /* field sign extension */
    uint32_t st_rest;         /* the other status bits (IE, PBX...) */

    int32_t budget;           /* instructions left in this slice */
    gsp_slice running_slice;  /* transient owner of the active execution slice */
    uint64_t executed;
    int stop;                 /* nonzero: leave gsp_run */
    const char *fault;
    uint32_t fault_pc;

    uint16_t io[32];          /* the CPU's I/O registers, 0xC0000000 + 16 * i */
    struct gsp_hw *hw;        /* the machine */
    uint32_t audio_ram_base; /* old RAM address of the C++ audio state, or zero */
    uint32_t process_ram_base; /* old address of the first C++ process slot, or zero */
    uint32_t object_ram_base;  /* old address of the first C++ sprite, or zero */
    uint32_t draw_ram_base;    /* old address of the projected rendering commands, or zero */
    uint32_t draw_cursor_address;
    uint32_t palette_ram_base; /* old addresses of native palette allocation and transfers */
    uint32_t frame_timing_base; /* old address of the native display timer and related words */
    uint32_t roster_ram_base; /* old address of the active wrestler slots */
    uint32_t camera_ram_base; /* camera coordinates and enable flag for fighter motion */

    uint32_t hist[64];        /* the last dispatch targets */
    unsigned hist_pos;

    void (*trace)(struct gsp *c, void *user);  /* called at every dispatch, if set */
    void *trace_user;
    struct gsp_block_profile *block_profile;
    /* Diagnostics since reset. Excluded from game state and snapshots. */
    uint64_t frame_dispatches, sync_dispatches, sync_calls, traps;
    gsp_call_profile *call_profile;
} gsp_t;

/* ---- memory: the machine's map (machine.cpp) ---- */
uint32_t gsp_read(gsp_t *c, uint32_t addr, int bits);
void gsp_write(gsp_t *c, uint32_t addr, int bits, uint32_t value);
uint32_t gsp_trap_target(gsp_t *c, int number);

/* work RAM (the game's object, game/game_ram.h), read and written directly when the access is byte aligned */
extern uint8_t *game_ram_bytes;
#define GSP_RAM_BASE 0x01000000u
#define GSP_RAM_BITS 0x00400000u
#define GSP_GAMEPLAY_AUDIO_BITS 1392u
#define GSP_PROCESS_HEADER_BITS 0x100u
#define GSP_PROCESS_HEADS_BITS 0x60u
#define GSP_LIST_HEADS_BITS 0xc0u
#define GSP_OBJECT_POOL_BITS (350u * 0x260u)
#define GSP_DRAW_QUEUE_BITS ((488u + 350u) * 192u)
#define GSP_PALETTE_RAM_BITS (80u * 32u + 60u * 64u)
#define GSP_FRAME_TIMING_BITS 80u
#define GSP_FRAME_TIMING_OFFSET 0x5c230u
#define GSP_DISPLAY_PAGE_BITS 0x1d0u
#define GSP_ROLLING_FRAME_BITS 0x210u
#define GSP_ROSTER_COUNT 7u
#define GSP_ROSTER_BITS (GSP_ROSTER_COUNT * 32u)
#define GSP_CAMERA_POS_BITS (3u * (GSP_ROSTER_COUNT + 1u) * 32u)
#define GSP_FIGHTER_MOTION_BITS 0x660u
#define GSP_DRONE_STATE_OFFSET 0x960u
#define GSP_DRONE_STATE_BITS 0x130u
#define GSP_PROCESS_NORMAL_STRIDE 0x600u
#define GSP_PROCESS_SPECIAL_STRIDE 0x1380u
#define GSP_PROCESS_NORMAL_BITS (150u * GSP_PROCESS_NORMAL_STRIDE)
#define GSP_PROCESS_SPECIAL_BITS (7u * GSP_PROCESS_SPECIAL_STRIDE)
#define GSP_PROCESS_TAUNT_WORD_BITS 0x5a0u

static inline int gsp_overlaps_gameplay_audio(const gsp_t *c, uint32_t addr, int bits)
{
    return c->audio_ram_base && addr + (uint32_t)bits - 1u - c->audio_ram_base <
        GSP_GAMEPLAY_AUDIO_BITS + (uint32_t)bits - 1u;
}

/* RAM accesses can straddle the start of a projected region. */
static inline int gsp_may_touch_process_pool(const gsp_t *c, uint32_t addr)
{
    const uint32_t off = addr - c->process_ram_base;
    if (off + 31u >= GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_SPECIAL_BITS + 31u) return 0;
    if (off < GSP_PROCESS_NORMAL_BITS) {
        const uint32_t within = off % GSP_PROCESS_NORMAL_STRIDE;
        return within < GSP_PROCESS_HEADER_BITS || within >= GSP_PROCESS_NORMAL_STRIDE - 31u ||
            within + 31u - GSP_PROCESS_TAUNT_WORD_BITS < 63u;
    }
    if (off >= GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_SPECIAL_BITS) return 1; /* before slot zero */
    const uint32_t within = (off - GSP_PROCESS_NORMAL_BITS) % GSP_PROCESS_SPECIAL_STRIDE;
    const uint32_t prefix = GSP_PROCESS_HEADER_BITS + (c->camera_ram_base ? GSP_FIGHTER_MOTION_BITS : 0);
    return within < prefix || within >= GSP_PROCESS_SPECIAL_STRIDE - 31u ||
        (c->camera_ram_base && within + 31u - GSP_DRONE_STATE_OFFSET < GSP_DRONE_STATE_BITS + 31u);
}

static inline int gsp_plain_ram(const gsp_t *c, uint32_t addr)
{
    return addr + 31u - c->audio_ram_base >= GSP_GAMEPLAY_AUDIO_BITS + 31u &&
        (!c->roster_ram_base || addr + 31u - c->roster_ram_base >= GSP_ROSTER_BITS + 31u) &&
        (!c->camera_ram_base || addr + 31u - c->camera_ram_base >= GSP_CAMERA_POS_BITS + 31u) &&
        (!c->palette_ram_base || addr + 31u - c->palette_ram_base >= GSP_PALETTE_RAM_BITS + 31u) &&
        (!c->frame_timing_base || (addr + 31u - c->frame_timing_base >= GSP_FRAME_TIMING_BITS + 31u &&
          addr + 31u - (GSP_RAM_BASE + GSP_DISPLAY_PAGE_BITS) >= 47u &&
          addr + 31u - (c->frame_timing_base + GSP_ROLLING_FRAME_BITS) >= 47u)) &&
        (!c->draw_ram_base || (addr + 31u - c->draw_ram_base >= GSP_DRAW_QUEUE_BITS + 31u &&
          addr + 31u - c->draw_cursor_address >= 63u)) &&
        (!c->object_ram_base || (addr - GSP_RAM_BASE >= GSP_LIST_HEADS_BITS &&
         addr + 31u - c->object_ram_base >= GSP_OBJECT_POOL_BITS + 31u)) &&
        (!c->process_ram_base || (addr - GSP_RAM_BASE >= GSP_PROCESS_HEADS_BITS && !gsp_may_touch_process_pool(c, addr)));
}

static inline uint32_t gsp_rd(gsp_t *c, uint32_t addr, int bits)
{
    uint32_t off = addr - GSP_RAM_BASE;
    if (off < GSP_RAM_BITS && (off & 7) == 0 && gsp_plain_ram(c, addr)) {
        const uint8_t *p = game_ram_bytes + (off >> 3);
        if (bits == 16) return (uint32_t)p[0] | (uint32_t)p[1] << 8;
        if (bits == 32) return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        if (bits == 8) return p[0];
    }
    return gsp_read(c, addr, bits);
}

static inline void gsp_wr(gsp_t *c, uint32_t addr, int bits, uint32_t v)
{
    if (addr == 0x010E7450u && getenv("WWF_ZVEL_TRACE"))
        fprintf(stderr, "zvel wr %08X pc %08X a3 %08X a4 %08X a13 %08X\n", v, c->pc, c->r[3], c->r[4], c->r[13]);
    uint32_t off = addr - GSP_RAM_BASE;
    if (off < GSP_RAM_BITS && (off & 7) == 0 && gsp_plain_ram(c, addr)) {
        uint8_t *p = game_ram_bytes + (off >> 3);
        if (bits == 8 || bits == 16 || bits == 32) {
            p[0] = (uint8_t)v;
            if (bits >= 16) p[1] = (uint8_t)(v >> 8);
            if (bits == 32) {
                p[2] = (uint8_t)(v >> 16);
                p[3] = (uint8_t)(v >> 24);
            }
            return;
        }
    }
    gsp_write(c, addr, bits, v);
}

/* ---- fields ---- */
static inline uint32_t gsp_sext(uint32_t v, int bits)
{
    if (bits >= 32) return v;
    uint32_t sign = 1u << (bits - 1);
    v &= (sign << 1) - 1;
    return (v ^ sign) - sign;
}

static inline uint32_t gsp_zext(uint32_t v, int bits) { return bits >= 32 ? v : v & ((1u << bits) - 1); }

static inline uint32_t gsp_ld(gsp_t *c, uint32_t addr, int f)
{
    uint32_t v = gsp_rd(c, addr, c->fs[f]);
    return c->fe[f] ? gsp_sext(v, c->fs[f]) : v;
}

static inline void gsp_st(gsp_t *c, uint32_t addr, int f, uint32_t v) { gsp_wr(c, addr, c->fs[f], gsp_zext(v, c->fs[f])); }

/* ---- flags ---- */
#define GSP_NZ(c, x) ((c)->n = (uint8_t)((uint32_t)(x) >> 31), (c)->z = (uint8_t)((x) == 0))

static inline uint32_t gsp_add(gsp_t *c, uint32_t a, uint32_t b, uint32_t carry)
{
    uint64_t wide = (uint64_t)a + b + carry;
    uint32_t r = (uint32_t)wide;
    c->c = (uint8_t)(wide >> 32);
    c->v = (uint8_t)((~(a ^ b) & (a ^ r)) >> 31);
    GSP_NZ(c, r);
    return r;
}

/* a - b - borrow; C = borrow */
static inline uint32_t gsp_sub(gsp_t *c, uint32_t a, uint32_t b, uint32_t borrow)
{
    uint32_t r = a - b - borrow;
    c->c = (uint8_t)((uint64_t)a < (uint64_t)b + borrow);
    c->v = (uint8_t)(((a ^ b) & (a ^ r)) >> 31);
    GSP_NZ(c, r);
    return r;
}

/* XY results: N = X zero, V = X sign, Z = Y zero, C = Y sign */
static inline uint32_t gsp_xy_flags(gsp_t *c, uint32_t r)
{
    uint16_t x = (uint16_t)r, y = (uint16_t)(r >> 16);
    c->n = (uint8_t)(x == 0);
    c->v = (uint8_t)(x >> 15);
    c->z = (uint8_t)(y == 0);
    c->c = (uint8_t)(y >> 15);
    return r;
}

static inline uint32_t gsp_addxy(gsp_t *c, uint32_t a, uint32_t b)
{
    uint32_t x = (uint16_t)(a + b), y = (uint16_t)((a >> 16) + (b >> 16));
    return gsp_xy_flags(c, y << 16 | x);
}

static inline uint32_t gsp_subxy(gsp_t *c, uint32_t a, uint32_t b)
{
    uint32_t x = (uint16_t)(a - b), y = (uint16_t)((a >> 16) - (b >> 16));
    return gsp_xy_flags(c, y << 16 | x);
}

/* ---- shifts, k = 0..31 ---- */
static inline uint32_t gsp_sll(gsp_t *c, uint32_t v, uint32_t k)
{
    c->c = (uint8_t)(k ? (v >> (32 - k)) & 1 : 0);
    if (k) v <<= k;
    c->z = (uint8_t)(v == 0);
    return v;
}

static inline uint32_t gsp_sla(gsp_t *c, uint32_t v, uint32_t k)
{
    uint32_t r = k ? v << k : v;
    uint32_t out = k ? (uint32_t)((int32_t)v >> (31 - k)) : 0;  /* the bits that pass the sign position */
    c->v = (uint8_t)(k && out != 0 && out != 0xFFFFFFFFu);
    c->c = (uint8_t)(k ? (v >> (32 - k)) & 1 : 0);
    GSP_NZ(c, r);
    return r;
}

static inline uint32_t gsp_srl(gsp_t *c, uint32_t v, uint32_t k)
{
    c->c = (uint8_t)(k ? (v >> (k - 1)) & 1 : 0);
    if (k) v >>= k;
    c->z = (uint8_t)(v == 0);
    return v;
}

static inline uint32_t gsp_sra(gsp_t *c, uint32_t v, uint32_t k)
{
    c->c = (uint8_t)(k ? (uint32_t)((int32_t)v >> (k - 1)) & 1 : 0);
    if (k) v = (uint32_t)((int32_t)v >> k);
    GSP_NZ(c, v);
    return v;
}

static inline uint32_t gsp_rl(gsp_t *c, uint32_t v, uint32_t k)
{
    uint32_t r = k ? (v << k) | (v >> (32 - k)) : v;
    c->c = (uint8_t)(k ? r & 1 : 0);
    c->z = (uint8_t)(r == 0);
    return r;
}

/* multiply / divide: register indices; an even rd works on the pair rd:rd+1 */
void gsp_mpys(gsp_t *c, int rs, int rd);
void gsp_mpyu(gsp_t *c, int rs, int rd);
void gsp_divs(gsp_t *c, int rs, int rd);
void gsp_divu(gsp_t *c, int rs, int rd);
void gsp_mods(gsp_t *c, int rs, int rd);
void gsp_modu(gsp_t *c, int rs, int rd);

/* ---- status register ---- */
static inline uint32_t gsp_get_st(const gsp_t *c)
{
    uint32_t st = c->st_rest & ~0xF0000FFFu;
    st |= (uint32_t)c->n << 31 | (uint32_t)c->c << 30 | (uint32_t)c->z << 29 | (uint32_t)c->v << 28;
    st |= (uint32_t)(c->fs[0] & 31) | (uint32_t)c->fe[0] << 5 | (uint32_t)(c->fs[1] & 31) << 6 | (uint32_t)c->fe[1] << 11;
    return st;
}

static inline void gsp_set_st(gsp_t *c, uint32_t st)
{
    c->n = (uint8_t)(st >> 31 & 1);
    c->c = (uint8_t)(st >> 30 & 1);
    c->z = (uint8_t)(st >> 29 & 1);
    c->v = (uint8_t)(st >> 28 & 1);
    c->fs[0] = (uint8_t)(st & 31);
    c->fe[0] = (uint8_t)(st >> 5 & 1);
    c->fs[1] = (uint8_t)(st >> 6 & 31);
    c->fe[1] = (uint8_t)(st >> 11 & 1);
    if (!c->fs[0]) c->fs[0] = 32;
    if (!c->fs[1]) c->fs[1] = 32;
    c->st_rest = st & ~0xF0000FFFu;
}

/* ---- stack ---- */
static inline void gsp_push(gsp_t *c, uint32_t v)
{
    c->r[GSP_SP] -= 32;
    gsp_wr(c, c->r[GSP_SP], 32, v);
}

static inline uint32_t gsp_pop(gsp_t *c)
{
    uint32_t v = gsp_rd(c, c->r[GSP_SP], 32);
    c->r[GSP_SP] += 32;
    return v;
}

/* ---- running ---- */
typedef void (*gsp_module_fn)(gsp_t *c);
typedef struct {
    uint32_t start, end;
    gsp_module_fn fn;
    const char *name;
} gsp_module;
extern const gsp_module gsp_modules[];   /* the generated table, by address */
extern const int gsp_nmodules;

void gsp_reset(gsp_t *c);
void gsp_run(gsp_t *c, int32_t budget);
/* Service pending board interrupts through RETI before the interrupted guest instruction runs. */
int gsp_service_interrupt(gsp_t *c, uint32_t return_pc);
/* The processor polls at this PC until the board next delivers an interrupt. Keep the real PC for RETI and saves. */
static inline void gsp_wait_for_interrupt(gsp_t *c, uint32_t pc)
{
    c->pc = pc;
    c->budget = 0;
}
/* CALLA from native C++ that waits for the RETS: the routine (original code, or native) runs right here, its
 * instructions not taken from the frame's budget (the game's course does not depend on it). 0: the machine stopped
 * (a fault, or the routine did not return: it must not sleep). */
int gsp_call(gsp_t *c, uint32_t addr);
/* Runs the code at addr until pc is `stop` (no return address pushed: e.g. code that comes back by EXGPC to a register
   holding `stop`); 0 if the machine stopped. kGspBack: an address no code has. */
#define kGspBack 0x00000010u
int gsp_run_until(gsp_t *c, uint32_t addr, uint32_t stop);
void gsp_trap(gsp_t *c, int n, uint32_t return_pc);
void gsp_unimplemented(gsp_t *c, uint32_t pc, const char *what);

/* the graphics instructions the game uses (the diagnostics, a few screens) */
void gsp_pixt_to_xy(gsp_t *c, uint32_t value, uint32_t xy);
void gsp_fill(gsp_t *c, int xy);
void gsp_pixblt_b_xy(gsp_t *c);
void gsp_line(gsp_t *c, int mode);
void gsp_drav(gsp_t *c, int rs, int rd);
uint32_t gsp_cvxyl(gsp_t *c, uint32_t xy);

#ifdef GSP_TRACE
void gsp_trace_insn(gsp_t *c, uint32_t addr);
#define GSP_TRACE_INSN(c, addr) gsp_trace_insn(c, addr)
#else
#define GSP_TRACE_INSN(c, addr) ((void)0)
#endif

static inline int gsp_irq_ready(const gsp_t *c)
{
    return (c->st_rest & GSP_ST_IE) && (c->io[0x11] & c->io[0x12] & 0x0E06u);
}

/* a block's start: back to the dispatcher when the slice is used up or an interrupt waits */
#define GSP_CODE_BASE 0xFF000000u
#define GSP_CODE_WORDS 0x100000u
/* Optional diagnostics. A gated observer starts at a real program entry, even inside a frame. */
struct gsp_block_profile {
    uint64_t *counts;
    uint32_t start;
    void *user;
    void (*observe)(void *user, uint32_t addr);
    /* native code took over the start block: observe it as reached (no block of the original ran there) */
    void (*started)(void *user);
};
static inline void gsp_profile_block(gsp_t *c, uint32_t addr)
{
    struct gsp_block_profile *p = c->block_profile;
    if (!p) return;
    if (p->counts) ++p->counts[(addr - GSP_CODE_BASE) >> 4];
    if (p->observe && (!p->start || addr == p->start)) p->observe(p->user, addr);
}

#define GSP_ENTER(c, addr, ninsn)                                                                                       \
    do {                                                                                                               \
        if ((c)->budget <= 0 || gsp_irq_ready(c)) {                                                                    \
            (c)->pc = (addr);                                                                                          \
            return;                                                                                                    \
        }                                                                                                              \
        gsp_profile_block((c), (addr));                                                                              \
        (c)->budget -= (ninsn);                                                                                        \
    } while (0)

/* ---- native replacements: the native code of an entry runs when the budget holds its longest path and no interrupt
 * waits, and it does all the routine does (its instructions taken from the budget); else, or when it declines (0),
 * the generated code runs. ---- */
typedef int (*gsp_native_fn)(gsp_t *c);
typedef struct {
    uint32_t addr;
    int32_t max_insns;
    gsp_native_fn fn;
    const char *name;
    uint64_t calls;
    uint64_t declined;
} gsp_native;

/* The entries themselves are the game's table (game/native_entries.h): the machine reaches it through these C
 * wrappers, which are all the generated code needs. */
int gsp_native_entries(void);
int gsp_native_register(uint32_t addr, int32_t max_insns, gsp_native_fn fn, const char *name);
/* A C++ entry that handles every invocation and accounts for its own slice (untimed GSP_NATIVE).
 * Dispatch may enter it directly, including when its translated module is absent. */
int gsp_native_register_entry(uint32_t addr, gsp_native_fn fn, const char *name);
void gsp_native_clear(void);
gsp_native *gsp_native_find(uint32_t addr);
/* Unconditional C++ entries only. Timed hooks can decline back to translated code. */
gsp_native *gsp_native_find_entry(uint32_t addr);
const gsp_native *gsp_native_list(int *n);

#define GSP_NATIVE_TIMED(c, addr, cost)                                                                                \
    do {                                                                                                               \
        if (gsp_native_entries()) {                                                                                        \
            gsp_native *nv_ = gsp_native_find(addr);                                                                   \
            if (nv_) {                                                                                                                 if ((c)->block_profile && (c)->block_profile->start == (addr) && (c)->block_profile->started)                              (c)->block_profile->started((c)->block_profile->user);                                             \
                (c)->pc = (addr); /* the native sees its entry in pc (reached by a goto, pc is the last jump's) */     \
                if ((c)->budget >= nv_->max_insns && (c)->budget >= (cost) && !gsp_irq_ready(c) && nv_->fn(c)) {       \
                    (c)->budget -= (cost);                                                                             \
                    nv_->calls++;                                                                                      \
                    return;                                                                                            \
                }                                                                                                      \
                nv_->declined++;                                                                                       \
            }                                                                                                          \
        }                                                                                                              \
    } while (0)

#define GSP_NATIVE(c, addr) GSP_NATIVE_TIMED(c, addr, 0)

#ifdef __cplusplus
}
#endif

#endif

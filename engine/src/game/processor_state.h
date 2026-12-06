// The processor state words the game's frame cycle saves and restores: the status register (flags,
// field sizes/extends, interrupt enable) and the process-pool projection test. The CPU header has
// the reference's copies (gsp_get_st / gsp_set_st / gsp_may_touch_process_pool); game code does not
// call them, so the standalone player carries no copy of the CPU's API and the frame boundary's
// state handling is the game's own. The bit layout is the board's (TMS34010 ST), fixed by the
// snapshots and the reference comparison.
#pragma once
#include <cstdint>

#include "cpu/gsp.h"

namespace wwf::game {

inline uint32_t status(const gsp_t *c)
{
    uint32_t st = c->st_rest & ~0xF0000FFFu;
    st |= static_cast<uint32_t>(c->n) << 31 | static_cast<uint32_t>(c->c) << 30 |
          static_cast<uint32_t>(c->z) << 29 | static_cast<uint32_t>(c->v) << 28;
    st |= static_cast<uint32_t>(c->fs[0] & 31) | static_cast<uint32_t>(c->fe[0]) << 5 |
          static_cast<uint32_t>(c->fs[1] & 31) << 6 | static_cast<uint32_t>(c->fe[1]) << 11;
    return st;
}

inline void set_status(gsp_t *c, uint32_t st)
{
    c->n = static_cast<uint8_t>(st >> 31 & 1);
    c->c = static_cast<uint8_t>(st >> 30 & 1);
    c->z = static_cast<uint8_t>(st >> 29 & 1);
    c->v = static_cast<uint8_t>(st >> 28 & 1);
    c->fs[0] = static_cast<uint8_t>(st & 31);
    c->fe[0] = static_cast<uint8_t>(st >> 5 & 1);
    c->fs[1] = static_cast<uint8_t>(st >> 6 & 31);
    c->fe[1] = static_cast<uint8_t>(st >> 11 & 1);
    if (!c->fs[0]) c->fs[0] = 32;
    if (!c->fs[1]) c->fs[1] = 32;
    c->st_rest = st & ~0xF0000FFFu;
}

// Whether a RAM access of up to 32 bits can cross the start of a projected process slot.
inline bool touches_process_pool(const gsp_t *c, uint32_t addr)
{
    const uint32_t off = addr - c->process_ram_base;
    if (off + 31u >= GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_SPECIAL_BITS + 31u) return false;
    if (off < GSP_PROCESS_NORMAL_BITS) {
        const uint32_t within = off % GSP_PROCESS_NORMAL_STRIDE;
        return within < GSP_PROCESS_HEADER_BITS || within >= GSP_PROCESS_NORMAL_STRIDE - 31u ||
               within + 31u - GSP_PROCESS_TAUNT_WORD_BITS < 63u;
    }
    if (off >= GSP_PROCESS_NORMAL_BITS + GSP_PROCESS_SPECIAL_BITS) return true;  // before slot zero
    const uint32_t within = (off - GSP_PROCESS_NORMAL_BITS) % GSP_PROCESS_SPECIAL_STRIDE;
    const uint32_t prefix = GSP_PROCESS_HEADER_BITS + (c->camera_ram_base ? GSP_FIGHTER_MOTION_BITS : 0);
    return within < prefix || within >= GSP_PROCESS_SPECIAL_STRIDE - 31u ||
           (c->camera_ram_base && within + 31u - GSP_DRONE_STATE_OFFSET < GSP_DRONE_STATE_BITS + 31u);
}

}  // namespace wwf::game

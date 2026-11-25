// DCSSOUND.ASM snd_update (each tick): the announcers' durations count down; each of the 4 sound channels counts its
// duration down, and at 0 either goes on with its tune script (do_tune_commands: the original's, with native
// continuations at its returns for channels 1-3) or drops its priority to 0.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1 };

constexpr uint32_t SND_UPDATE = 0xFF8AD7C0u, CHAN_BLK0 = 0xFF8AD940u, CHAN_BLK_STEP = 0x160, SUPEXIT = 0xFF8ADEC0u;
constexpr uint32_t VINCEDUR = 0x01116E80u, RANDYDUR = 0x01116EA0u, HOWARDDUR = 0x01116EC0u, CHAN1PRI = 0x01116D30u,
                   CHAN_STEP = 0x50, DUR = 0x10, SCP = 0x20;

Probe p_ann("snd_update: an announcer counts down"), p_ch("snd_update: a channel counts down"),
    p_end("snd_update: a channel done: priority 0"), p_tune("snd_update: a tune script goes on (the original)");

// From channel `first` (0..3).
bool snd_update_from(gsp_t *c, Blocks &blk, int first)
{
    for (int i = first; i < 4; i++) {
        const uint32_t b = CHAN_BLK0 + CHAN_BLK_STEP * (uint32_t)i, pri = CHAN1PRI + CHAN_STEP * (uint32_t)i;
        LEAF_BLK(b, 2);                                             // supN
        c->r[A0] = mov_ld(c, pri + DUR, 0);
        if (c->z) continue;
        hit(p_ch);
        LEAF_BLK(b + 0x40, 3);
        c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
        gsp_st(c, pri + DUR, 0, c->r[A0]);
        if (!c->z) continue;
        LEAF_BLK(b + 0x90, 2);
        c->r[A1] = mov_ld(c, pri + SCP, 1);
        if (!c->z) {
            hit(p_tune);
            continue_original(c, b + 0xD0);                         // movi chanNpri,a0; callr do_tune_commands
            return false;
        }
        hit(p_end);
        LEAF_BLK(b + 0x130, 1);                                     // supN5
        gsp_st(c, pri, 0, c->r[A1]);
    }
    LEAF_BLK(SUPEXIT, 1);
    leaf_rets(c);
    return true;
}

bool snd_update(gsp_t *c, Blocks &blk)
{
    const uint32_t ann[3][2] = {{SND_UPDATE, VINCEDUR}, {0xFF8AD840u, RANDYDUR}, {0xFF8AD8C0u, HOWARDDUR}};
    for (const auto &a : ann) {
        LEAF_BLK(a[0], 2);
        c->r[A0] = mov_ld(c, a[1], 0);
        if (!c->z) {
            hit(p_ann);
            LEAF_BLK(a[0] + 0x40, 2);
            c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
            gsp_st(c, a[1], 0, c->r[A0]);
        }
    }
    return snd_update_from(c, blk, 0);
}

// A channel block (sup1-4) or supexit from the dispatcher (the quantum ran out there).
template <int N>
bool from_channel(gsp_t *c, Blocks &blk) { return snd_update_from(c, blk, N); }

// After do_tune_commands of channel N (1..3): `jruc` to the next channel.
template <int N>
bool after_tune(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(CHAN_BLK0 + CHAN_BLK_STEP * (uint32_t)(N - 1) + 0x120, 1);
    return snd_update_from(c, blk, N);
}

}  // namespace

bool register_snd_update(const SymbolLookup &sym, std::string &error)
{
    if (sym("vincedur") != VINCEDUR || sym("chan1pri") != CHAN1PRI || sym("chan4pri") != CHAN1PRI + 3 * CHAN_STEP ||
        sym("sup2") != CHAN_BLK0 + CHAN_BLK_STEP || sym("supexit") != SUPEXIT) {
        error = "DCSSOUND.ASM is not laid out as expected (snd_update)";
        return false;
    }
    if (!register_leaves(sym, error, {{"snd_update", SND_UPDATE, leaf_entry<snd_update>}})) return false;
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {0xFF8ADA60u, leaf_entry<after_tune<1>>},
        {0xFF8ADBC0u, leaf_entry<after_tune<2>>},
        {0xFF8ADD20u, leaf_entry<after_tune<3>>},
        {CHAN_BLK0, leaf_entry<from_channel<0>>},
        {CHAN_BLK0 + CHAN_BLK_STEP, leaf_entry<from_channel<1>>},
        {CHAN_BLK0 + 2 * CHAN_BLK_STEP, leaf_entry<from_channel<2>>},
        {CHAN_BLK0 + 3 * CHAN_BLK_STEP, leaf_entry<from_channel<3>>},
        {SUPEXIT, leaf_entry<from_channel<4>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "snd_update@after do_tune_commands")) {
            error = "cannot register native snd_update continuations";
            return false;
        }
    return true;
}

}  // namespace wwf::native

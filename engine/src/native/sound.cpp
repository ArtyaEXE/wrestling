// DCSSOUND.ASM: sound calls. triple_sound picks one of the four channels for a sound (a free one, or the one with the
// lowest priority if this sound outranks it) and sends its call to the sound board (SNDSND: two bytes to the sound
// port, each followed by a poll of the board's ready bit). table_sound first picks a random sound from a table.
// The port accesses go through the same memory interface as the original's, in the same order and at the same
// point of the time slice (the emulated board is always ready: poll_sirq ends on its first read).
#include "native/native.h"
#include "game/sound_port.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, B3 = 19 };

constexpr uint32_t TABLE_SOUND = 0xFF8A99F0u, TRIPLE_SOUND = 0xFF8ACE40u, SEND_RETS = 0xFF8AD390u,
                   TSND1 = 0xFF8AD3C0u, TSND2 = 0xFF8AD490u, TSND3 = 0xFF8AD570u, TSND4 = 0xFF8AD650u,
                   TSND7 = 0xFF8AD720u, TSND9 = 0xFF8AD760u,
                   BLOCK_WOOSH = 0xFF8B6EC0u;
constexpr uint32_t LOCKUP_CALL = 0x211;

uint32_t soundsup, chan_pri[4], chan_dur[4], chan_snd[4], sndtab, sndtab_end, random_sound_tables;

Probe p_ts_lockup("triple_sound: call 211h (LOCKUP, original)"), p_ts_off("triple_sound: sounds off");
Probe p_ts_bad("triple_sound: index out of the table"), p_ts_skip("triple_sound: empty entry");
Probe p_ts_zcall("triple_sound: no channel 1 call"), p_ts_free("triple_sound: a free channel");
Probe p_ts_bump("triple_sound: bumps the lowest priority"), p_ts_lower("triple_sound: outranked, not played");
Probe p_ts_ch[4] = {Probe("triple_sound: channel 1"), Probe("triple_sound: channel 2"),
                    Probe("triple_sound: channel 3"), Probe("triple_sound: channel 4")};
Probe p_tbl_random("table_sound: random sound table");

}  // namespace

// triple_sound: a0 = sound number -> carry set if it was sent. Registers kept (a14 = channel:duration if sent).
bool triple_sound(gsp_t *c, Blocks &blk)
{
    int ch = 0;
    LEAF_BLK(TRIPLE_SOUND, 2);
    gsp_sub(c, c->r[A3], LOCKUP_CALL, 0);
    if (c->z) {
        hit(p_ts_lockup);
        continue_original(c, 0xFF8ACE70u);
        return false;
    }
    LEAF_BLK(0xFF8ACE80u, 2);                                       // #okx
    c->r[B3] = mov_ld(c, soundsup, 0);
    if (!c->z) {
        hit(p_ts_off);
        goto send_rets;
    }
    LEAF_BLK(0xFF8ACEC0u, 4);
    c->r[A14] = 0;
    c->z = 1;
    push_regs(c, {A0, A1, A2, A3, A4, A5, A6});
    c->r[A0] = mov(c, c->r[A0]);
    if (c->n) goto bad;
    LEAF_BLK(0xFF8ACF20u, 4);
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A0] = gsp_add(c, c->r[A0], sndtab, 0);
    gsp_sub(c, c->r[A0], sndtab_end, 0);
    if (!c->c) goto bad;                                            // jrhs
    LEAF_BLK(0xFF8ACFB0u, 2);                                       // tsnd0
    {
        const uint32_t t = gsp_ld(c, c->r[A0], 0);
        c->r[A0] += c->fs[0];
        c->r[A1] = mov(c, t);                                       // priority : duration
    }
    if (c->z) {
        hit(p_ts_skip);
        goto tsnd9;
    }
    LEAF_BLK(0xFF8ACFD0u, 6);
    c->r[A4] = mov(c, c->r[A1]);
    c->r[A1] = gsp_srl(c, c->r[A1], 8);                             // priority
    c->r[A4] = gsp_sll(c, c->r[A4], 24);
    c->r[A4] = gsp_srl(c, c->r[A4], 24);                            // duration
    {
        const uint32_t t = gsp_ld(c, c->r[A0], 0);
        c->r[A0] += c->fs[0];
        c->r[A3] = mov(c, t);                                       // channel 1 call
    }
    if (c->z) {
        hit(p_ts_zcall);
        LEAF_BLK(0xFF8AD7A0u, 1);                                   // #zcall
        goto tsnd9;
    }
    {
        static const uint32_t free_blk[4] = {0xFF8AD030u, 0xFF8AD070u, 0xFF8AD0B0u, 0xFF8AD0F0u};
        for (int i = 0; i < 4; i++) {                               // a free channel?
            LEAF_BLK(free_blk[i], 2);
            c->r[A0] = mov_ld(c, chan_pri[i], 0);
            if (c->z) {
                hit(p_ts_free);
                ch = i;
                goto tsnd;
            }
        }
    }
    // All in use: the one with the lowest priority (the first of equals), if this sound outranks it.
    LEAF_BLK(0xFF8AD130u, 5);
    c->r[A5] = mov_ld(c, chan_pri[0], 0);
    c->r[A6] = mov(c, TSND1);
    {
        static const uint32_t cmp_blk[3] = {0xFF8AD130u, 0xFF8AD220u, 0xFF8AD2B0u};
        static const uint32_t cmp_n[3] = {5, 3, 3};
        static const uint32_t low_blk[3] = {0xFF8AD1E0u, 0xFF8AD270u, 0xFF8AD300u};
        static const uint32_t tsnd[3] = {TSND2, TSND3, TSND4};
        for (int i = 0; i < 3; i++) {
            if (i) LEAF_BLK(cmp_blk[i], (int32_t)cmp_n[i]);
            c->r[A14] = mov_ld(c, chan_pri[i + 1], 0);
            gsp_sub(c, c->r[A14], c->r[A5], 0);
            if (!is_ge(c)) {
                LEAF_BLK(low_blk[i], 2);
                c->r[A5] = mov(c, c->r[A14]);
                c->r[A6] = mov(c, tsnd[i]);
            }
        }
    }
    LEAF_BLK(0xFF8AD340u, 2);                                       // #lowest_found
    gsp_sub(c, c->r[A1], c->r[A5], 0);
    if (is_lt(c)) {
        hit(p_ts_lower);
        LEAF_BLK(0xFF8AD370u, 1);                                   // #no_preempt
        pop_regs(c, {A6, A5, A4, A3, A2, A1, A0});
        goto send_rets;
    }
    hit(p_ts_bump);
    LEAF_BLK(0xFF8AD360u, 1);                                       // jump a6
    ch = c->r[A6] == TSND1 ? 0 : c->r[A6] == TSND2 ? 1 : c->r[A6] == TSND3 ? 2 : 3;
tsnd:
    hit(p_ts_ch[ch]);
    {
        static const uint32_t tsnd_blk[4] = {TSND1, TSND2, TSND3, TSND4};
        static const int32_t tsnd_n[4] = {5, 6, 6, 5};
        LEAF_BLK(tsnd_blk[ch], tsnd_n[ch]);
    }
    gsp_st(c, chan_pri[ch], 0, c->r[A1]);
    gsp_st(c, chan_dur[ch], 0, c->r[A4]);
    if (ch == 0) {
        c->r[A2] = mov(c, 0x10000);                                 // [1,0]
        gsp_st(c, chan_snd[0], 0, c->r[A3]);
    } else {
        c->r[A3] = gsp_add(c, c->r[A3], (uint32_t)ch, 0);           // the channel's own call
        gsp_st(c, chan_snd[ch], 0, c->r[A3]);
        c->r[A2] = mov(c, (uint32_t)(ch + 1) << 16);
    }
    LEAF_BLK(TSND7, 1);
    if (!game::call_cpp<game::send_sound_word>(c)) return false;
    LEAF_BLK(0xFF8AD740u, 2);
    c->r[A2] = (c->r[A2] & 0xFFFF0000u) | (c->r[A4] & 0xFFFFu);     // movx a4,a2
    c->r[A14] = mov(c, c->r[A2]);
tsnd9:
    LEAF_BLK(TSND9, 3);
    pop_regs(c, {A6, A5, A4, A3, A2, A1, A0});
    c->c = 1;
    leaf_rets(c);
    return true;
bad:
    hit(p_ts_bad);
    LEAF_BLK(0xFF8AD7B0u, 1);                                       // #a0hi / #a0lo
    goto tsnd9;
send_rets:
    LEAF_BLK(SEND_RETS, 3);
    c->r[A14] = 0;
    c->z = 1;
    c->c = 0;
    leaf_rets(c);
    return true;
}

// table_sound: a0 = sound, or (bit 12) a random sound table -> triple_sound.
bool table_sound(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(TABLE_SOUND, 2);
    c->z = !((c->r[A0] >> 12) & 1);
    if (c->z) return triple_sound(c, blk);
    hit(p_tbl_random);
    LEAF_BLK(0xFF8A9A20u, 7);
    push_l(c, c->r[A2]);
    c->r[A0] ^= 0x1000;
    c->z = c->r[A0] == 0;
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A0] = gsp_add(c, c->r[A0], random_sound_tables, 0);
    c->r[A2] = mov_ld(c, c->r[A0], 1);
    {
        const uint32_t t = gsp_ld(c, c->r[A2], 0);
        c->r[A2] += c->fs[0];
        c->r[A0] = mov(c, t);                                       // how many
    }
    if (!call_leaf(c, 0xFF8A9AF0u, rndrng0)) return false;
    LEAF_BLK(0xFF8A9AF0u, 5);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
    c->r[A0] = mov_ld(c, c->r[A2], 0);
    c->r[A2] = pop_l(c);
    return triple_sound(c, blk);
}

bool block_woosh(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BLOCK_WOOSH, 2);
    c->r[A0] = mov(c, 0x16);
    if (!call_leaf(c, 0xFF8B6F10u, triple_sound)) return false;
    LEAF_BLK(0xFF8B6F10u, 1);
    leaf_rets(c);
    return true;
}

namespace {

// triple_sound after SNDSND ran through the original (it stopped inside).
bool triple_after_send(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF8AD740u, 2);
    c->r[A2] = (c->r[A2] & 0xFFFF0000u) | (c->r[A4] & 0xFFFFu);
    c->r[A14] = mov(c, c->r[A2]);
    LEAF_BLK(TSND9, 3);
    pop_regs(c, {A6, A5, A4, A3, A2, A1, A0});
    c->c = 1;
    leaf_rets(c);
    return true;
}

}  // namespace

bool register_sound(const SymbolLookup &sym, std::string &error)
{
    soundsup = need(sym, "SOUNDSUP", error);
    const char *pri[4] = {"chan1pri", "chan2pri", "chan3pri", "chan4pri"};
    const char *dur[4] = {"chan1dur", "chan2dur", "chan3dur", "chan4dur"};
    const char *snd[4] = {"chan1snd", "chan2snd", "chan3snd", "chan4snd"};
    for (int i = 0; i < 4; i++) {
        chan_pri[i] = need(sym, pri[i], error);
        chan_dur[i] = need(sym, dur[i], error);
        chan_snd[i] = need(sym, snd[i], error);
    }
    sndtab = need(sym, "triple_sndtab", error);
    sndtab_end = need(sym, "triple_end", error);
    random_sound_tables = need(sym, "__blk205#random_sound_tables", error);
    if (!error.empty()) return false;
    if (sym("tsnd1") != TSND1 || sym("tsnd7") != TSND7 || sym("tsnd9") != TSND9 || sym("send_rets") != SEND_RETS ||
        sym("tsnd4") != TSND4) {
        error = "DCSSOUND.ASM is not laid out as expected (triple_sound)";
        return false;
    }
    if (!register_leaves(sym, error,
                         {{"table_sound", TABLE_SOUND, leaf_entry<table_sound>},
                          {"triple_sound", TRIPLE_SOUND, leaf_entry<triple_sound>},
                          {"BLOCK_WOOSH", BLOCK_WOOSH, leaf_entry<block_woosh>}})) return false;
    if (!gsp_native_register(0xFF8AD740u, 1, leaf_entry<triple_after_send>, "triple_sound@after SNDSND")) {
        error = "cannot register native triple_sound@after SNDSND";
        return false;
    }
    return true;
}

}  // namespace wwf::native

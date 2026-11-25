// DCSSOUND.ASM: sound calls. triple_sound picks one of the four channels for a sound (a free one, or the one with the
// lowest priority if this sound outranks it) and sends its call to the sound board (SNDSND: two bytes to the sound
// port, each followed by a poll of the board's ready bit). table_sound first picks a random sound from a table.
// The port accesses go through the same memory interface as the original's, in the same order and at the same
// point of the time slice (the emulated board is always ready: poll_sirq ends on its first read).
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, B3 = 19 };

constexpr uint32_t TABLE_SOUND = 0xFF8A99F0u, TRIPLE_SOUND = 0xFF8ACE40u, SEND_RETS = 0xFF8AD390u,
                   TSND1 = 0xFF8AD3C0u, TSND2 = 0xFF8AD490u, TSND3 = 0xFF8AD570u, TSND4 = 0xFF8AD650u,
                   TSND7 = 0xFF8AD720u, TSND9 = 0xFF8AD760u, SNDSND = 0xFF8AE680u, POLL_SIRQ = 0xFF8AE860u,
                   BLOCK_WOOSH = 0xFF8B6EC0u;
constexpr uint32_t LOCKUP_CALL = 0x211, B_SIRQ_BYTE = 4, POLL_TRIES = 390 / 3;

uint32_t soundsup, chan_pri[4], chan_dur[4], chan_snd[4], sndtab, sndtab_end, random_sound_tables, sound_addr,
    soundirq_addr;

Probe p_ts_lockup("triple_sound: call 211h (LOCKUP, original)"), p_ts_off("triple_sound: sounds off");
Probe p_ts_bad("triple_sound: index out of the table"), p_ts_skip("triple_sound: empty entry");
Probe p_ts_zcall("triple_sound: no channel 1 call"), p_ts_free("triple_sound: a free channel");
Probe p_ts_bump("triple_sound: bumps the lowest priority"), p_ts_lower("triple_sound: outranked, not played");
Probe p_ts_ch[4] = {Probe("triple_sound: channel 1"), Probe("triple_sound: channel 2"),
                    Probe("triple_sound: channel 3"), Probe("triple_sound: channel 4")};
Probe p_snd_off("SNDSND: sounds off"), p_snd_null("SNDSND: null call"), p_snd_wait("poll_sirq: board busy");
Probe p_tbl_random("table_sound: random sound table");

// poll_sirq: wait (at most 130 reads) for the board's ready bit.
bool poll_sirq(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(POLL_SIRQ, 1);
    c->r[A4] = mov(c, POLL_TRIES);
    for (;;) {
        LEAF_BLK(0xFF8AE880u, 4);                                   // #poll3
        c->r[A1] = mov_ld(c, soundirq_addr, 1);
        c->r[A1] = gsp_add(c, c->r[A1], B_SIRQ_BYTE, 0);
        c->r[A1] = mov(c, gsp_sext(gsp_rd(c, c->r[A1], 8), 8));
        if (c->n) break;
        hit(p_snd_wait);
        LEAF_BLK(0xFF8AE8F0u, 1);
        if (--c->r[A4] == 0) break;                                 // dsj a4,#poll3
    }
    LEAF_BLK(0xFF8AE900u, 1);                                       // #poll9
    leaf_rets(c);
    return true;
}

// SNDSND: a3 = sound call -> high byte, low byte to the sound port. Registers kept.
bool sndsnd(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SNDSND, 3);
    push_regs(c, {A0, A1, A2, A3, A4});
    c->r[A0] = mov_ld(c, soundsup, 0);
    if (!c->z) {
        hit(p_snd_off);
        goto sendx;
    }
    LEAF_BLK(0xFF8AE6E0u, 2);
    c->r[A3] = mov(c, c->r[A3]);
    if (c->n) {
        hit(p_snd_null);
        goto sendx;
    }
    LEAF_BLK(0xFF8AE700u, 6);
    c->r[A0] = mov(c, c->r[A3]);
    c->r[A3] = gsp_sll(c, c->r[A3], 16);
    c->r[A3] = gsp_srl(c, c->r[A3], 24);                            // high byte
    c->r[A4] = mov_ld(c, sound_addr, 1);
    gsp_st(c, c->r[A4], 0, c->r[A3]);
    c->r[A2] = 2;                                                   // movk
    do {
        LEAF_BLK(0xFF8AE780u, 1);                                   // dsj a2,$
    } while (--c->r[A2] != 0);
    LEAF_BLK(0xFF8AE790u, 1);
    if (!call_leaf(c, 0xFF8AE7B0u, poll_sirq)) return false;
    LEAF_BLK(0xFF8AE7B0u, 5);
    c->r[A0] = gsp_sll(c, c->r[A0], 24);
    c->r[A0] = gsp_srl(c, c->r[A0], 24);                            // low byte
    c->r[A4] = mov_ld(c, sound_addr, 1);
    gsp_st(c, c->r[A4], 0, c->r[A0]);
    if (!call_leaf(c, 0xFF8AE830u, poll_sirq)) return false;
sendx:
    LEAF_BLK(0xFF8AE830u, 2);
    pop_regs(c, {A4, A3, A2, A1, A0});
    leaf_rets(c);
    return true;
}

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
    if (!call_leaf(c, 0xFF8AD740u, sndsnd)) return false;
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

// FIND_AND_KILL_ENDLESS: an endless sound on (ENDLESS_SOUND = its number): its two channel words cleared, its stop
// call sent, ENDLESS_SOUND 0. Registers kept.
constexpr uint32_t FAKE = 0xFF8B6A00u, FAKE_R = 0xFF8B6B50u, FAKE_END = 0xFF8B6B90u, ENDLESS_SOUND = 0x01117210u,
                   WHICH_CHANNEL = 0xFF8B6BC0u;
Probe p_fake_none("FIND_AND_KILL_ENDLESS: none"), p_fake_kill("FIND_AND_KILL_ENDLESS: killed");
bool fake_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == FAKE_R) goto r;
    if (at == FAKE_END) goto end;
    LEAF_BLK(FAKE, 3);
    push_regs(c, {A0, A1, A3, A14});
    c->r[A0] = mov_ld(c, ENDLESS_SOUND, 0);
    if (c->z) {
        hit(p_fake_none);
        goto end;
    }
    hit(p_fake_kill);
    LEAF_BLK(0xFF8B6A60u, 11);
    c->r[A14] = mov(c, c->r[A0]);
    c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
    c->r[A14] = gsp_sll(c, c->r[A14], 7);
    c->r[A14] = gsp_add(c, c->r[A14], WHICH_CHANNEL, 0);
    c->r[A0] = mov_ld(c, c->r[A14], 1);
    c->r[A14] += c->fs[1];
    c->r[A1] = 0;
    c->z = 1;
    gsp_st(c, c->r[A0], 1, c->r[A1]);
    c->r[A0] = mov_ld(c, c->r[A14], 1);
    c->r[A14] += c->fs[1];
    gsp_st(c, c->r[A0], 1, c->r[A1]);
    c->r[A3] = mov_ld(c, c->r[A14], 0);
    if (!call_leaf(c, FAKE_R, sndsnd)) return false;
r:
    LEAF_BLK(FAKE_R, 2);
    c->r[A3] = 0;
    c->z = 1;
    gsp_st(c, ENDLESS_SOUND, 0, c->r[A3]);
end:
    LEAF_BLK(FAKE_END, 2);
    pop_regs(c, {A14, A3, A1, A0});
    leaf_rets(c);
    return true;
}
bool find_and_kill_endless(gsp_t *c, Blocks &blk) { return fake_at(c, blk, FAKE); }

namespace {

template <uint32_t A>
bool fake_entry(gsp_t *c, Blocks &blk) { return fake_at(c, blk, A); }

// WHO_IS_IT: a0 = sound -> which announcer: a1 = his channel word, a2 = his duration word, a14 = *a2, C clear;
// not an announcer call: C set.
constexpr uint32_t WHO_IS_IT = 0xFF8AC3C0u, TRIPLE_SNDTAB = 0xFF8A14B0u;
bool who_is_it(gsp_t *c, Blocks &blk)
{
    uint32_t err = 0, chan = 0, dur = 0;
    LEAF_BLK(WHO_IS_IT, 5);
    c->r[A1] = mov(c, c->r[A0]);
    c->r[A1] = gsp_sll(c, c->r[A1], 5);
    c->r[A1] = gsp_add(c, c->r[A1], TRIPLE_SNDTAB, 0);
    gsp_sub(c, c->r[A1], 0xFF8A30B0u, 0);                           // announcer_start
    if (is_lt(c)) {
        err = 0xFF8AC710u;
        goto error;
    }
    LEAF_BLK(0xFF8AC450u, 2);
    gsp_sub(c, c->r[A1], 0xFF8A4EB0u, 0);                           // vince_end
    if (is_lt(c)) goto vince;
    LEAF_BLK(0xFF8AC490u, 2);
    gsp_sub(c, c->r[A1], 0xFF8A5410u, 0);                           // randy_end
    if (is_lt(c)) goto randy;
    LEAF_BLK(0xFF8AC4D0u, 2);
    gsp_sub(c, c->r[A1], 0xFF8A54B0u, 0);                           // howards_end
    if (is_lt(c)) goto howard;
    LEAF_BLK(0xFF8AC510u, 2);
    gsp_sub(c, c->r[A1], 0xFF8A6AB0u, 0);                           // more_jerry
    if (is_lt(c)) {
        err = 0xFF8AC730u;
        goto error;
    }
    LEAF_BLK(0xFF8AC550u, 2);
    gsp_sub(c, c->r[A1], 0xFF8A7510u, 0);                           // triple_end
    if (is_ge(c)) {
        err = 0xFF8AC750u;
        goto error;
    }
    LEAF_BLK(0xFF8AC590u, 1);                                       // jruc #randy
randy:
    LEAF_BLK(0xFF8AC610u, 3);
    chan = 0x01116E90u;
    dur = 0x01116EA0u;
    goto cont;
vince:
    LEAF_BLK(0xFF8AC5A0u, 3);
    chan = 0x01116E70u;
    dur = 0x01116E80u;
    goto cont;
howard:
    LEAF_BLK(0xFF8AC680u, 2);
    chan = 0x01116EB0u;
    dur = 0x01116EC0u;
cont:
    c->r[A1] = mov(c, chan);
    c->r[A2] = mov(c, dur);
    LEAF_BLK(0xFF8AC6E0u, 3);
    c->c = 0;
    c->r[A14] = mov_ld(c, c->r[A2], 0);
    leaf_rets(c);
    return true;
error:
    LEAF_BLK(err, 2);
    c->c = 1;
    leaf_rets(c);
    return true;
}

}  // namespace

// announcer_sound: a0 = an announcer call. His previous call still on (his channel word set): that channel gets this
// one (priority and duration stored, the call sent); else it goes out as an ordinary triple_sound and the channel
// word / duration are taken from it. a0 = -1 on an error. Registers a1-a5 kept.
constexpr uint32_t ANNOUNCER_SOUND = 0xFF8AC770u, AS_R_WHO = 0xFF8AC7B0u, AS_R_SEND = 0xFF8ACB70u,
                   AS_R_TRIPLE = 0xFF8ACBE0u, AS_END = 0xFF8ACC50u;
Probe p_as_cut("announcer_sound: cuts his own call off"), p_as_new("announcer_sound: a new call (triple_sound)"),
    p_as_err("announcer_sound: not an announcer call / no channel");
bool announcer_sound_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    int ch = 0;
    switch (at) {
    case ANNOUNCER_SOUND: break;
    case AS_R_WHO: goto r_who;
    case AS_R_SEND: goto r_send;
    case AS_R_TRIPLE: goto r_triple;
    case AS_END: goto end;
    default: return false;
    }
    LEAF_BLK(ANNOUNCER_SOUND, 2);
    push_regs(c, {A1, A2, A3, A4, A5});
    if (!call_leaf(c, AS_R_WHO, who_is_it)) return false;
r_who:
    LEAF_BLK(AS_R_WHO, 1);
    if (c->c) {
        hit(p_as_err);
        LEAF_BLK(0xFF8ACB80u, 2);
        c->r[A0] = mov(c, 0xFFFFFFFFu);
        goto end;
    }
    LEAF_BLK(0xFF8AC7C0u, 1);
    if (c->z) {
        hit(p_as_new);
        LEAF_BLK(0xFF8ACBB0u, 1);                                   // #no_cutoff
        if (!call_leaf(c, AS_R_TRIPLE, triple_sound)) return false;
        goto r_triple;
    }
    hit(p_as_cut);
    LEAF_BLK(0xFF8AC7D0u, 10);
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A0] = gsp_add(c, c->r[A0], TRIPLE_SNDTAB, 0);
    c->r[A3] = mov_ld(c, c->r[A0], 0);
    c->r[A3] &= 0xFF;
    c->z = c->r[A3] == 0;
    c->r[A4] = mov_ld(c, c->r[A0], 0);
    c->r[A0] += c->fs[0];
    c->r[A4] = gsp_sra(c, c->r[A4], 8);
    c->r[A5] = mov_ld(c, c->r[A0], 0);
    c->r[A0] += c->fs[0];
    c->r[A0] = mov_ld(c, c->r[A1], 0);
    c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
    if (!c->z) {
        static const uint32_t blks[3] = {0xFF8AC8B0u, 0xFF8AC8E0u, 0xFF8AC910u};
        for (ch = 1; ch < 4; ch++) {
            LEAF_BLK(blks[ch - 1], 3);
            c->r[A5] = gsp_add(c, c->r[A5], 1, 0);
            c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
            if (c->z) break;
        }
        if (ch == 4) {
            hit(p_as_err);
            LEAF_BLK(0xFF8AC940u, 2);
            c->r[A0] = mov(c, 0xFFFFFFFFu);
            goto end;
        }
    }
    {
        static const uint32_t cblk[4] = {0xFF8AC970u, 0xFF8AC9E0u, 0xFF8ACA50u, 0xFF8ACAC0u};
        LEAF_BLK(cblk[ch], ch == 3 ? 2 : 3);
        gsp_st(c, chan_pri[ch], 0, c->r[A4]);
        gsp_st(c, chan_dur[ch], 0, c->r[A3]);
    }
    LEAF_BLK(0xFF8ACB20u, 4);                                       // #fire
    gsp_st(c, c->r[A2], 0, c->r[A3]);
    c->r[A0] = mov(c, c->r[A3]);
    c->r[A3] = mov(c, c->r[A5]);
    if (!call_leaf(c, AS_R_SEND, sndsnd)) return false;
r_send:
    LEAF_BLK(AS_R_SEND, 1);
    goto end;
r_triple:
    LEAF_BLK(AS_R_TRIPLE, 5);
    gsp_st(c, c->r[A2], 0, c->r[A14]);
    c->r[A0] = mov(c, c->r[A14]);
    c->r[A0] &= 0xFF;
    c->z = c->r[A0] == 0;
    c->r[A14] = gsp_sra(c, c->r[A14], 16);
    gsp_st(c, c->r[A1], 0, c->r[A14]);
end:
    LEAF_BLK(AS_END, 2);
    pop_regs(c, {A5, A4, A3, A2, A1});
    leaf_rets(c);
    return true;
}
bool announcer_sound(gsp_t *c, Blocks &blk) { return announcer_sound_at(c, blk, ANNOUNCER_SOUND); }

namespace {

template <uint32_t A>
bool as_entry(gsp_t *c, Blocks &blk) { return announcer_sound_at(c, blk, A); }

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
    sound_addr = need(sym, "_sound_addr", error);
    soundirq_addr = need(sym, "_soundirq_addr", error);
    if (!error.empty()) return false;
    if (sym("tsnd1") != TSND1 || sym("tsnd7") != TSND7 || sym("tsnd9") != TSND9 || sym("send_rets") != SEND_RETS ||
        sym("tsnd4") != TSND4) {
        error = "DCSSOUND.ASM is not laid out as expected (triple_sound)";
        return false;
    }
    if (!register_leaves(sym, error,
                         {{"table_sound", TABLE_SOUND, leaf_entry<table_sound>},
                          {"triple_sound", TRIPLE_SOUND, leaf_entry<triple_sound>},
                          {"SNDSND", SNDSND, leaf_entry<sndsnd>},
                          {"BLOCK_WOOSH", BLOCK_WOOSH, leaf_entry<block_woosh>},
                          {"FIND_AND_KILL_ENDLESS", FAKE, leaf_entry<find_and_kill_endless>},
                          {"WHO_IS_IT", WHO_IS_IT, leaf_entry<who_is_it>},
                          {"announcer_sound", ANNOUNCER_SOUND, leaf_entry<announcer_sound>}}))
        return false;
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{FAKE_R, leaf_entry<fake_entry<FAKE_R>>},
                                   {FAKE_END, leaf_entry<fake_entry<FAKE_END>>},
                                   {AS_R_WHO, leaf_entry<as_entry<AS_R_WHO>>},
                                   {AS_R_SEND, leaf_entry<as_entry<AS_R_SEND>>},
                                   {AS_R_TRIPLE, leaf_entry<as_entry<AS_R_TRIPLE>>},
                                   {AS_END, leaf_entry<as_entry<AS_END>>}})
        if (!gsp_native_register(addr, 1, fn, "announcer sound (a return)")) {
            error = "cannot register native announcer sound returns";
            return false;
        }
    if (!gsp_native_register(0xFF8AD740u, 1, leaf_entry<triple_after_send>, "triple_sound@after SNDSND")) {
        error = "cannot register native triple_sound@after SNDSND";
        return false;
    }
    return true;
}

}  // namespace wwf::native

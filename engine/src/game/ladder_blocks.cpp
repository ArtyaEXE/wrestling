// PROGRESS.ASM: sliding and clipping the fourteen fixed blocks on the match ladder.
#include "game/game.h"

namespace wwf::game {
namespace {
constexpr uint32_t kSource = 32, kDestination = 64, kSize = 96, kUnclippedSource = 160, kStride = 192;
uint32_t first_block, move_entry, top, bottom, left_edge, right_edge, prcslp;
constexpr uint32_t kOpenReturn = 0xff9aac20u, kOpenWake = 0xff9aad30u, kOpenEnd = 0xff9aad50u,
                   kCloseReturn = 0xff9ab400u, kCloseWake = 0xff9ab510u, kCloseEnd = 0xff9ab530u;
using native::hit;
using native::Probe;
Probe no_source("MOVE_BLOC: empty"), left("MOVE_BLOC: left half"), right("MOVE_BLOC: right half"),
    clipped("MOVE_BLOC: clip left source"), shown("MOVE_BLOC: visible"), hidden("MOVE_BLOC: hidden"),
    slide("progress screen: blocks slide (a tick)");

int finish_block(gsp_t *c, bool visible)
{
    auto &r = c->r;
    r[A1] = native::mov_ld(c, r[A2], 1);
    if (visible) {
        hit(shown);
        r[A1] |= 0x80000000u;
    } else {
        hit(hidden);
        r[A1] &= 0x7fffffffu;
        c->c = 0;  // SLL 1 followed by SRL 1.
    }
    c->z = r[A1] == 0;
    gsp_st(c, r[A2], 1, r[A1]);
    return returns(c);
}

int move_block(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t block = r[A2];
    r[A0] = native::mov_ld(c, block + kSource, 1);
    if (!r[A0]) {
        hit(no_source);
        return returns(c);
    }
    const uint32_t x = rd_word(c, block + kDestination);
    if (static_cast<int32_t>(x) >= 200) {
        hit(right);
        r[A0] = x - r[A9];
        gsp_st(c, block + kDestination, 0, r[A0]);
        const uint32_t edge = r[A0] - 400;
        if (static_cast<int32_t>(rd_word(c, right_edge)) > static_cast<int32_t>(edge))
            gsp_st(c, right_edge, 0, edge);
        r[A3] = rd_word(c, block + kSize) + edge;
        const uint32_t excess = static_cast<int32_t>(r[A3]) < 0 ? 0 : r[A3];
        gsp_st(c, block, 0, excess);
        gsp_sub(c, r[A0], 399, 0);
        return finish_block(c, !native::is_gt(c));
    }

    hit(left);
    // The low control word records the previous clip. Undo it before applying this frame's step.
    r[A0] = x - rd_word(c, block) + r[A9];
    r[A11] = r[A0];
    const uint32_t far_edge = rd_word(c, block + kSize) + r[A0];
    if (static_cast<int32_t>(rd_word(c, left_edge)) < static_cast<int32_t>(far_edge))
        gsp_st(c, left_edge, 0, far_edge);
    r[A3] = gsp_ld(c, block + kUnclippedSource, 1);
    r[A1] = 0;
    if (static_cast<int32_t>(r[A0]) < 0) {
        hit(clipped);
        r[A0] = 0u - r[A0];
        r[A1] = r[A0];
        r[A5] = (rd_word(c, block + 16) >> 12) & 7;
        gsp_mpyu(c, A1, A5);
        r[A3] += r[A5];
    }
    r[A11] += r[A1];
    gsp_st(c, block + kDestination, 0, r[A11]);
    gsp_st(c, block, 0, r[A1]);
    r[A4] = rd_word(c, block + kSize);
    gsp_sub(c, r[A1], r[A4], 0);
    const bool visible = !native::is_ge(c);
    if (visible) gsp_st(c, block + kSource, 1, r[A3]);
    return finish_block(c, visible);
}

template <bool Opening>
int next_block(gsp_t *c)
{
    return native::call_original(c, move_entry, Opening ? kOpenReturn : kCloseReturn);
}

template <bool Opening>
int slide_blocks(gsp_t *c)
{
    hit(slide);
    c->r[A10] = 14;
    c->r[A2] = native::mov(c, first_block);
    if (Opening) {
        c->r[A0] = 0;
        c->z = 1;
        gsp_st(c, right_edge, 1, 0);
        gsp_st(c, left_edge, 1, 0);
    } else {
        gsp_st(c, right_edge, 1, gsp_ld(c, bottom, 1));
        gsp_st(c, left_edge, 1, gsp_ld(c, top, 1));
    }
    return next_block<Opening>(c);
}

template <bool Opening>
int block_moved(gsp_t *c)
{
    c->r[A2] = gsp_add(c, c->r[A2], kStride, 0);
    if (--c->r[A10]) return next_block<Opening>(c);
    gsp_st(c, bottom, 1, gsp_ld(c, right_edge, 1));
    gsp_st(c, top, 1, gsp_ld(c, left_edge, 1));
    return sleep(c, prcslp, 1, Opening ? kOpenWake : kCloseWake);
}

template <bool Opening>
int slide_wake(gsp_t *c)
{
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    if (c->r[A8]) return slide_blocks<Opening>(c);
    c->pc = Opening ? kOpenEnd : kCloseEnd;
    return 1;
}
}  // namespace

bool register_ladder_blocks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    first_block = s("PROG_BLOC_START");
    move_entry = s("MOVE_BLOC");
    top = s("TOP_LEFT"); bottom = s("BOT_RIGHT");
    left_edge = s("TOP_LEFT_2"); right_edge = s("BOT_RIGHT_2");
    prcslp = s("PRCSLP");
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {move_entry, move_block, "MOVE_BLOC"}, {s("OPEN_ACROSS_MORE"), slide_blocks<true>, "OPEN_ACROSS_MORE"},
        {s("MOVE_ACROSS_MORE"), slide_blocks<false>, "MOVE_ACROSS_MORE"},
        {s("OPEN_NEXT_BLOC"), next_block<true>, "OPEN_NEXT_BLOC"}, {s("MOVE_NEXT_BLOC"), next_block<false>, "MOVE_NEXT_BLOC"},
        {kOpenReturn, block_moved<true>, "OPEN_NEXT_BLOC: return"}, {kCloseReturn, block_moved<false>, "MOVE_NEXT_BLOC: return"},
        {kOpenWake, slide_wake<true>, "OPEN_ACROSS_MORE: wake"}, {kCloseWake, slide_wake<false>, "MOVE_ACROSS_MORE: wake"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game

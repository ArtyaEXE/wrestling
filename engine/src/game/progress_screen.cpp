// PROGRESS.ASM match ladder and SCREEN.ASM display queue.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {

// Bit offsets in the chip process and its display block.
constexpr uint32_t kBlock = eq::mproc::PDATA + 0x20, kAnimation = eq::mproc::PDATA + 0x40,
                   kDelay = eq::mproc::PDATA + 0x60;
constexpr uint32_t kSource = 0x20, kDestination = 0x40;
uint32_t move_bits_addr, prclsp, sucide;

using native::Probe;
using native::hit;
Probe tick("MOVE_BITS: a tick"), removed("MOVE_BITS: off the bottom"),
    waiting("MOVE_BITS: keep current frame"), advance("MOVE_BITS: the next frame"), jump("MOVE_BITS: animation jump");

void animate_chip(gsp_t *c, uint32_t process, uint32_t block)
{
    const uint32_t remaining = rd_word(c, process + kDelay) - 1;
    if (remaining) {
        hit(waiting);
        wr_word(c, process + kDelay, remaining);
        return;
    }

    hit(advance);
    uint32_t cursor = rd_long(c, process + kAnimation);
    uint32_t delay = rd_word(c, cursor);
    while (static_cast<int32_t>(delay) < 0) {
        hit(jump);
        cursor = rd_long(c, cursor + 16);
        delay = rd_word(c, cursor);
    }
    const uint32_t image = rd_long(c, cursor + 16);
    wr_word(c, process + kDelay, delay);
    wr_long(c, block + kSource, rd_long(c, image + eq::sys::ISAG));
    wr_long(c, process + kAnimation, cursor + 48);
}

int move_bits(gsp_t *c)
{
    hit(tick);
    const uint32_t process = c->r[A13];
    const uint32_t block = rd_long(c, process + kBlock);
    // CREATE_BITS gives the process Y, Y velocity, X, X velocity in A8..A11 (16.16).
    c->r[A9] += eq::game::GRAVITY - 0x3000;
    c->r[A8] += c->r[A9];
    if (static_cast<int32_t>(c->r[A8]) >= (255 << 16)) {
        hit(removed);
        c->r[A0] = 0;
        wr_long(c, block + kSource, 0);
        return die(c, sucide);
    }
    c->r[A10] += c->r[A11];
    wr_long(c, block + kDestination, (c->r[A8] & 0xffff0000u) | (c->r[A10] >> 16));
    animate_chip(c, process, block);

    // SLOOP hands the wake address to PRCLSP in A7 without pushing a return address.
    c->r[A0] = 1;
    c->r[A7] = move_bits_addr;
    c->pc = prclsp;
    return 1;
}

// The display interrupt consumes six longwords per image from the opposite end of the queue.
constexpr int kPageOffset = GSP_B(2), kDmaStatus = GSP_B(11), kQueued = GSP_B(13);
constexpr uint32_t kDmaInterruptEnable = 0xC0000111u;
uint32_t blocks, shake, dma_entry, dma_resume, ignore_block;

Probe submitted("dma_it_out"), started("dma_it_out: DMA started (trap 1)"),
    queued("dma_it_out: already queued"), busy("dma_it_out: DMA busy"), drained("dma_it_out: negative count"),
    empty("BLAST_OUT_PROGRESS_TRANS: empty source"), hidden("BLAST_OUT_PROGRESS_TRANS: hidden block"),
    emitted("BLAST_OUT_PROGRESS_TRANS: a block out");

int finish_dma(gsp_t *c)
{
    c->st_rest |= GSP_ST_IE;
    return returns(c);
}

int dma_it_out(gsp_t *c)
{
    hit(submitted);
    c->r[A1] = c->r[kPageOffset];
    c->r[A10] = gsp_addxy(c, c->r[A10], c->r[A1]);
    for (int r : {A5, A8, A9, A10, A11, A12}) {
        c->r[A4] -= 32;
        wr_long(c, c->r[A4], c->r[r]);
    }
    c->r[kQueued] = gsp_add(c, c->r[kQueued], 1, 0);
    if (native::is_gt(c)) {
        hit(queued);
        return returns(c);
    }

    c->st_rest &= ~GSP_ST_IE;
    c->fs[0] = 1;
    c->fe[0] = 0;
    c->r[A1] = 1;
    gsp_st(c, kDmaInterruptEnable, 0, c->r[A1]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    c->r[B0] = native::mov_ld(c, c->r[kDmaStatus], 0);
    if (c->n) {
        hit(busy);
        return finish_dma(c);
    }
    native::mov(c, c->r[kQueued]);
    if (c->n) {
        hit(drained);
        return finish_dma(c);
    }
    hit(started);
    gsp_trap(c, 1, dma_resume);
    return 1;
}

int scan_blocks(gsp_t *c)
{
    do {
        // Control, source, destination, size, palette pointer, then the saved unmodified source.
        for (int r : {A12, A11, A10, A9, A8}) {
            c->r[r] = rd_long(c, c->r[A2]);
            c->r[A2] += 32;
        }
        c->r[A2] = gsp_add(c, c->r[A2], 32, 0);
        if (!native::mov(c, c->r[A11])) {
            hit(empty);
        } else if (static_cast<int32_t>(native::mov(c, c->r[A12])) >= 0) {
            hit(hidden);
        } else {
            hit(emitted);
            c->r[A1] = native::mov_ld(c, shake, 1);
            c->r[A10] = gsp_add(c, c->r[A10], c->r[A1], 0);
            c->r[A8] = native::mov_ld(c, c->r[A8] + 0x20, 0);
            return native::call_original(c, dma_entry, ignore_block);
        }
    } while (--c->r[A0]);
    return returns(c);
}

int next_block(gsp_t *c)
{
    return --c->r[A0] ? scan_blocks(c) : returns(c);
}

int blast_progress(gsp_t *c)
{
    c->r[A0] = 14 + 40;  // Fixed ladder blocks followed by flying chips.
    c->r[A5] = 0x01000100u;
    c->r[A2] = blocks;
    return scan_blocks(c);
}

}  // namespace

bool register_ladder(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    move_bits_addr = s("MOVE_BITS");
    prclsp = s("PRCLSP");
    sucide = s("SUCIDE");
    blocks = s("PROG_BLOC_START");
    shake = s("SCREEN_SHAKE");
    dma_entry = s("dma_it_out");
    dma_resume = s("#dmaok");
    ignore_block = s("IGNORE_BLOCK");
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"MOVE_BITS", move_bits}, {"BLAST_OUT_PROGRESS_TRANS", blast_progress},
        {"BLAST_NEXT_BLOC", scan_blocks}, {"IGNORE_BLOCK", next_block},
        {"dma_it_out", dma_it_out}, {"#dmaok", finish_dma}, {"DUMRETS", returns}
    };
    if (!error.empty()) return false;
    for (const auto &[name, fn] : entries) {
        const uint32_t address = s(name);
        if (!error.empty()) return false;
        if (!gsp_native_register(address, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game

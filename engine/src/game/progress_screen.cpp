// PROGRESS.ASM: processes on the match ladder screen.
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

}  // namespace

bool register_progress_chips(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    move_bits_addr = s("MOVE_BITS");
    prclsp = s("PRCLSP");
    sucide = s("SUCIDE");
    if (!error.empty()) return false;
    if (!gsp_native_register(move_bits_addr, 1, move_bits, "MOVE_BITS (C++)")) {
        error = "cannot register MOVE_BITS";
        return false;
    }
    return true;
}
}  // namespace wwf::game

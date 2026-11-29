#include "game/game.h"
#include "machine/machine.h"
#include "native/native.h"
#include "xlat/eq.h"
#include <cstdio>

namespace {
using namespace wwf;
using namespace game;

bool check_boundary(bool native_code, bool unblank, int line)
{
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return false;
    auto &c = m.cpu;
    const char *name = unblank ? "display_unblank" : "display_blank";
    gsp_native_clear();
    if (native_code && !native::register_waits([&](const char *n){ return m.symbol(n); }, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return false;
    }

    gsp_set_st(&c, 0x30 | GSP_ST_IE);
    c.r[SP] = eq::sys::STCKST;
    gsp_push(&c, kGspBack);
    c.pc = m.symbol(name);
    constexpr uint16_t initial_blank = 0x55, sync_start = 0x22;
    // The two adjacent GSP I/O registers are HEBLNK and HSBLNK.
    c.io[1] = initial_blank;
    c.io[2] = sync_start;
    // Eight original instructions cover entry, one poll and the completed return.
    constexpr int slice = 8;
    m.frame_insns = 100 * machine::kLinesPerFrame;
    m.vcount_base = 100 * line - m.frame_insns + slice;
    gsp_run(&c, slice);
    const bool ready = line >= 274;
    const uint16_t expected_blank = ready ? (unblank ? eq::display::HEBLNKINIT : sync_start) : initial_blank;
    if (c.stop || bool(c.st_rest & GSP_ST_IE) != ready || (c.pc == kGspBack) != ready || c.io[1] != expected_blank) {
        std::fprintf(stderr, "%s %s line %d: HEBLNK %04x IE %d returned %d stop %d\n",
                     native_code ? "native" : "original", name, line, c.io[1], int(bool(c.st_rest & GSP_ST_IE)),
                     int(c.pc == kGspBack), int(c.stop));
        return false;
    }
    return true;
}
}

int check_beam_wait()
{
    for (bool native_code : {false, true})
        for (bool unblank : {false, true})
            for (int line : {273, 274})
                if (!check_boundary(native_code, unblank, line)) return 1;
    std::puts("display blank and unblank matched on both sides of EOSINT (8 cases)");
    return 0;
}

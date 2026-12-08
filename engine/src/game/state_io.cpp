// The FWM3 snapshot (game/state_io.h): the machine's fields and the RAM image, byte for byte as the
// reference's Machine::save_state / load_state write them.
#include "game/board_snapshot.h"

#include "game/state_bind.h"
#include "machine/machine.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wwf::game {

namespace {
constexpr uint32_t kStateMagic = 0x334D5746u;  // "FWM3" (FWM2 + CMOS, the sound queue, VCOUNT's base, the caller's)
}

bool save_state(machine::Machine &m, const std::string &path, const std::string &extra)
{
    std::FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = true;
    auto put = [&](const void *p, size_t n) { ok = ok && std::fwrite(p, 1, n, f) == n; };
    put(&kStateMagic, 4);
    // The format keeps the whole register array and the pc: the game's own continuation and stack go in
    // where the CPU registers would (cpu.r/cpu.pc are only the compatibility view).
    uint32_t saved_registers[32];
    std::copy(std::begin(m.cpu.r), std::end(m.cpu.r), saved_registers);
    saved_registers[GSP_SP] = stack_pointer(&m.cpu);
    if (const auto timer = m.process_frame.display_timer)
        saved_registers[0] = *timer;  // The board-format screen wait carries its saved timer in A0.
    put(saved_registers, sizeof saved_registers);
    const uint32_t saved_pc = program_counter(&m.cpu);
    put(&saved_pc, 4);
    put(&m.cpu.st_rest, 4);
    const uint8_t flags[8] = {m.cpu.n, m.cpu.c, m.cpu.z, m.cpu.v, m.cpu.fs[0], m.cpu.fs[1], m.cpu.fe[0], m.cpu.fe[1]};
    put(flags, 8);
    put(&m.cpu.budget, 4);
    put(m.cpu.io, sizeof m.cpu.io);
    put(m.dma, sizeof m.dma);
    const uint16_t regs[7] = {m.win_l, m.win_r, m.win_t, m.win_b, m.cmapsel, m.sysctrl, m.vmux};
    put(regs, sizeof regs);
    const int pic[4] = {m.pic_running, m.pic_bit12, m.pic_last_cmd, m.pic_index};
    put(pic, sizeof pic);
    put(m.pic_serial, sizeof m.pic_serial);
    put(&m.pic_out, 1);
    put(&m.frames, 8);
    put(&m.hcount_seed, 4);
    m.visit_snapshot_ram(put);
    put(m.fb.data(), m.fb.size() * 2);
    put(m.colram.data(), m.colram.size() * 2);
    put(m.cmos.data(), m.cmos.size());
    const int snd[4] = {m.sound.have_high, m.sound.boot_pending, m.sound.reset_held, m.sound.reply_count};
    put(snd, sizeof snd);
    put(&m.sound.high, 2);
    put(m.sound.replies, sizeof m.sound.replies);
    put(&m.vcount_base, 4);
    put(extra.data(), extra.size());
    return std::fclose(f) == 0 && ok;
}

bool load_state(machine::Machine &m, const std::string &path, std::string *extra, const ValidateSnapshotTail &validate)
{
    if (!read_board_snapshot(m, path, extra, validate)) return false;
    restore_state(m);
    seed_execution_state(&m.cpu, m.cpu.pc, m.cpu.r[GSP_SP]);
    m.screen.show(m.cpu.io[9]);
    return true;
}

}  // namespace wwf::game

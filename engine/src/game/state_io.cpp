// The FWM3 snapshot (game/state_io.h): the machine's fields and the RAM image, byte for byte as the
// reference's Machine::save_state / load_state write them.
#include "game/state_io.h"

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

bool load_state(machine::Machine &m, const std::string &path, std::string *extra)
{
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = true;
    auto get = [&](void *p, size_t n) { ok = ok && std::fread(p, 1, n, f) == n; };
    uint32_t magic = 0;
    get(&magic, 4);
    if (!ok || magic != kStateMagic) {
        std::fclose(f);
        return false;
    }
    uint32_t saved_registers[32];
    get(saved_registers, sizeof saved_registers);
    std::copy(std::begin(saved_registers), std::end(saved_registers), m.cpu.r);
    uint32_t saved_pc = 0;
    get(&saved_pc, 4);
    get(&m.cpu.st_rest, 4);
    uint8_t flags[8];
    get(flags, 8);
    m.cpu.n = flags[0], m.cpu.c = flags[1], m.cpu.z = flags[2], m.cpu.v = flags[3];
    m.cpu.fs[0] = flags[4], m.cpu.fs[1] = flags[5], m.cpu.fe[0] = flags[6], m.cpu.fe[1] = flags[7];
    get(&m.cpu.budget, 4);
    get(m.cpu.io, sizeof m.cpu.io);
    get(m.dma, sizeof m.dma);
    uint16_t regs[7];
    get(regs, sizeof regs);
    m.win_l = regs[0], m.win_r = regs[1], m.win_t = regs[2], m.win_b = regs[3], m.cmapsel = regs[4], m.sysctrl = regs[5],
    m.vmux = regs[6];
    int pic[4];
    get(pic, sizeof pic);
    m.pic_running = pic[0], m.pic_bit12 = pic[1], m.pic_last_cmd = pic[2], m.pic_index = pic[3];
    get(m.pic_serial, sizeof m.pic_serial);
    get(&m.pic_out, 1);
    get(&m.frames, 8);
    get(&m.hcount_seed, 4);
    get(m.ram.data(), m.ram.size());
    get(m.fb.data(), m.fb.size() * 2);
    get(m.colram.data(), m.colram.size() * 2);
    get(m.cmos.data(), m.cmos.size());
    int snd[4];
    get(snd, sizeof snd);
    m.sound.have_high = snd[0], m.sound.boot_pending = snd[1], m.sound.reset_held = snd[2], m.sound.reply_count = snd[3];
    get(&m.sound.high, 2);
    get(m.sound.replies, sizeof m.sound.replies);
    get(&m.vcount_base, 4);
    if (extra) {  // the rest: the caller's
        extra->clear();
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) extra->append(buf, n);
    }
    std::fclose(f);
    if (ok && m.cpu.audio_ram_base)
        m.gameplay_audio.restore(m.cpu.audio_ram_base, m.ram.data() + (m.cpu.audio_ram_base - machine::kRamBase) / 8);
    if (ok) {
        restore_state(m);
        seed_execution_state(&m.cpu, saved_pc, saved_registers[GSP_SP]);
        m.screen.show(m.cpu.io[9]);
    }
    return ok;
}

}  // namespace wwf::game

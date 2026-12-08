#pragma once

#include "game/state_io.h"
#include "machine/machine.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace wwf::game {

// Read the board image and validate the caller's data before changing the live machine.
inline bool read_board_snapshot(machine::Machine &m, const std::string &path, std::string *extra,
                                const ValidateSnapshotTail &validate)
{
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = true;
    auto get = [&](void *p, size_t n) { ok = ok && std::fread(p, 1, n, f) == n; };

    uint32_t magic = 0;
    get(&magic, 4);
    if (!ok || magic != 0x334D5746u) {
        std::fclose(f);
        return false;
    }

    // A truncated snapshot must be rejected before anything is copied into the machine: every field is read
    // into a local, and the state is committed only once the whole fixed part has arrived.
    uint32_t saved_registers[32];
    get(saved_registers, sizeof saved_registers);
    uint32_t saved_pc = 0;
    get(&saved_pc, 4);
    uint32_t st_rest = 0;
    get(&st_rest, 4);
    uint8_t flags[8] = {};
    get(flags, 8);
    uint32_t budget = 0;
    get(&budget, 4);
    std::vector<uint16_t> io(std::size(m.cpu.io)), dma(std::size(m.dma));
    get(io.data(), io.size() * sizeof(uint16_t));
    get(dma.data(), dma.size() * sizeof(uint16_t));
    uint16_t io_regs[7];
    get(io_regs, sizeof io_regs);
    int pic[4];
    get(pic, sizeof pic);
    uint8_t pic_serial[16];
    get(pic_serial, sizeof pic_serial);
    uint8_t pic_out = 0;
    get(&pic_out, 1);
    uint64_t frames = 0;
    get(&frames, 8);
    uint32_t hcount_seed = 0;
    get(&hcount_seed, 4);
    std::vector<uint8_t> ram(m.ram.size()), cmos(m.cmos.size());
    std::vector<uint16_t> fb(m.fb.size()), colram(m.colram.size());
    get(ram.data(), ram.size());
    get(fb.data(), fb.size() * 2);
    get(colram.data(), colram.size() * 2);
    get(cmos.data(), cmos.size());
    int snd[4];
    get(snd, sizeof snd);
    uint16_t sound_high = 0;
    get(&sound_high, 2);
    std::vector<uint16_t> replies(std::size(m.sound.replies));
    get(replies.data(), replies.size() * sizeof(uint16_t));
    uint32_t vcount_base = 0;
    get(&vcount_base, 4);
    std::string tail;
    if (ok && (extra || validate)) {
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) tail.append(buf, n);
        ok = !std::ferror(f);
    }
    std::fclose(f);
    if (!ok || (validate && !validate(tail))) return false;
    if (extra) *extra = std::move(tail);

    std::copy(std::begin(saved_registers), std::end(saved_registers), m.cpu.r);
    m.cpu.pc = saved_pc;
    m.cpu.st_rest = st_rest;
    m.cpu.n = flags[0], m.cpu.c = flags[1], m.cpu.z = flags[2], m.cpu.v = flags[3];
    m.cpu.fs[0] = flags[4], m.cpu.fs[1] = flags[5], m.cpu.fe[0] = flags[6], m.cpu.fe[1] = flags[7];
    m.cpu.budget = budget;
    std::copy(io.begin(), io.end(), m.cpu.io);
    std::copy(dma.begin(), dma.end(), m.dma);
    m.win_l = io_regs[0], m.win_r = io_regs[1], m.win_t = io_regs[2], m.win_b = io_regs[3], m.cmapsel = io_regs[4],
    m.sysctrl = io_regs[5], m.vmux = io_regs[6];
    m.pic_running = pic[0], m.pic_bit12 = pic[1], m.pic_last_cmd = pic[2], m.pic_index = pic[3];
    std::copy(std::begin(pic_serial), std::end(pic_serial), m.pic_serial);
    m.pic_out = pic_out;
    m.frames = frames;
    m.hcount_seed = hcount_seed;
    std::copy(ram.begin(), ram.end(), m.ram.begin());
    std::copy(fb.begin(), fb.end(), m.fb.begin());
    std::copy(colram.begin(), colram.end(), m.colram.begin());
    std::copy(cmos.begin(), cmos.end(), m.cmos.begin());
    m.sound.have_high = snd[0], m.sound.boot_pending = snd[1], m.sound.reset_held = snd[2], m.sound.reply_count = snd[3];
    m.sound.high = sound_high;
    std::copy(replies.begin(), replies.end(), m.sound.replies);
    m.vcount_base = vcount_base;

    if (m.cpu.audio_ram_base)
        m.gameplay_audio.restore(m.cpu.audio_ram_base, m.ram.data() + (m.cpu.audio_ram_base - machine::kRamBase) / 8);
    return true;
}

}  // namespace wwf::game

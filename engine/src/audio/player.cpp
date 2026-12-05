#include "audio/player.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace wwf::audio {

namespace {

uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }
uint16_t le16(const unsigned char *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

// Above the knee the mix is bent smoothly towards full scale instead of clipping hard.
float limit(float x)
{
    constexpr float knee = 24576.0f, room = 32767.0f - knee;
    float a = std::fabs(x);
    if (a <= knee) return x;
    a -= knee;
    a = knee + room * a / (room + a);
    return x < 0 ? -a : a;
}

}  // namespace

bool load_wav(const std::string &path, Wave &out, std::string &error)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "cannot read " + path;
        return false;
    }
    std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0) {
        error = path + ": not a WAV file";
        return false;
    }
    int fmt = 0, bits = 0;
    out = Wave{};
    for (size_t p = 12; p + 8 <= d.size();) {
        const uint32_t len = le32(&d[p + 4]);
        const unsigned char *body = &d[p + 8];
        if (p + 8 + len > d.size()) break;
        if (!std::memcmp(&d[p], "fmt ", 4) && len >= 16) {
            fmt = le16(body);
            out.channels = le16(body + 2);
            out.rate = static_cast<int>(le32(body + 4));
            bits = le16(body + 14);
        } else if (!std::memcmp(&d[p], "data", 4)) {
            out.samples.resize(len / 2);
            for (size_t i = 0; i < out.samples.size(); i++) out.samples[i] = static_cast<int16_t>(le16(body + 2 * i));
        }
        p += 8 + len + (len & 1);
    }
    if (fmt != 1 || bits != 16 || out.channels < 1 || out.channels > 2 || out.rate <= 0) {
        error = path + ": not 16-bit PCM mono / stereo";
        return false;
    }
    return true;
}

int Player::file_index(const std::string &name)
{
    for (size_t i = 0; i < files_.size(); i++)
        if (files_[i].name == name) return static_cast<int>(i);
    files_.push_back(File{name, 0, {}});
    return static_cast<int>(files_.size() - 1);
}

bool Player::open(const std::string &dir, int out_rate, std::string &error)
{
    dir_ = dir;
    out_rate_ = out_rate;
    std::ifstream f(dir + "/sounds.txt");
    if (!f) {
        error = "cannot read " + dir + "/sounds.txt (extract the sounds first: dcsrip ROMDIR " + dir + ")";
        return false;
    }
    for (int v = 0; v < 256; v++) vol_master_[v] = vol_channel_[v] = v * 65536 / 255;  // linear until the table says
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        std::string kind;
        in >> kind;
        if (kind == "rate") {
            in >> rate_;
        } else if (kind == "boot") {
            std::string name;
            if (in >> name) boot_file_ = file_index(name);
        } else if (kind == "sound") {
            std::string code, name;
            Entry e;
            if (!(in >> code >> e.channel >> name >> e.delay >> e.loop_start >> e.loop_len)) continue;
            // channels 0-4 as listed; one dcsrip could not find (-1: the crowd) on channel 5
            if (e.channel < 0 || e.channel > 4) e.channel = kCrowdChannel;
            e.delay = std::max(e.delay, 0L);
            e.file = file_index(name);
            entries_[static_cast<uint16_t>(std::stoul(code, nullptr, 16))] = e;
        } else if (kind == "stop") {
            int code, ch;
            if (!(in >> code)) continue;
            unsigned mask = 0;
            while (in >> ch)
                if (ch >= 0 && ch < kChannels) mask |= 1u << ch;
            stop_masks_[static_cast<uint16_t>(code)] = mask;
        } else if (kind == "volume") {
            std::string which;
            in >> which;
            int32_t *g = which == "master" ? vol_master_ : which == "channel" ? vol_channel_ : nullptr;
            int32_t t[256];
            int n = 0;
            while (n < 256 && in >> t[n]) n++;
            if (g && n == 256) std::copy(t, t + 256, g);
        }
    }
    if (entries_.empty()) {
        error = dir + "/sounds.txt lists no sounds";
        return false;
    }
    return true;
}

const Wave *Player::wave(int file)
{
    if (file < 0 || file >= static_cast<int>(files_.size())) return nullptr;
    File &f = files_[file];
    if (f.state == 0) {
        std::string err;
        f.state = load_wav(dir_ + "/" + f.name, f.wave, err) ? 1 : -1;
        if (f.state < 0) std::fprintf(stderr, "sound: %s\n", err.c_str());
    }
    return f.state > 0 && f.wave.frames() ? &f.wave : nullptr;
}

void Player::start(int ch, const Entry &e)
{
    Voice &v = voice_[ch];
    v = Voice{};
    const Wave *w = wave(e.file);
    if (!w) return;
    v.wave = w;
    v.step = static_cast<double>(w->rate) / out_rate_;
    v.delay = static_cast<long>(static_cast<double>(e.delay) * out_rate_ / rate_);
    if (e.loop_start >= 0) {  // the table's loop is in its own time: into the file's
        const double k = static_cast<double>(w->rate) / rate_;
        v.loop_start = std::lround(e.loop_start * k);
        v.loop_end = std::min(static_cast<long>(std::lround((e.loop_start + e.loop_len) * k)),
                              static_cast<long>(w->frames()));
        if (v.loop_end <= v.loop_start) v.loop_start = -1;
    }
    stats_.started++;
}

void Player::stop(unsigned mask)
{
    for (int c = 0; c < kChannels; c++)
        if (mask & (1u << c)) voice_[c].wave = nullptr;
}

bool Player::awaiting_boot_byte() const
{
    return since_reset_ >= 0 && since_reset_ < static_cast<long>(out_rate_) * 270 / 1000 && !bypassed_;
}

void Player::event(SoundEvent event)
{
    switch (event.kind) {
    case SoundEvent::reset_asserted: reset(true); break;
    case SoundEvent::reset_released: reset(false); break;
    case SoundEvent::boot_pulse: receive_byte(static_cast<uint8_t>(event.value)); break;
    case SoundEvent::port_byte: byte(event.value); break;
    case SoundEvent::command_word:
        if (!in_reset_ && !have_high_ && !awaiting_boot_byte()) command(event.value);
        else event.write_port_bytes([this](int value) { receive_byte(static_cast<uint8_t>(value)); });
        break;
    }
}

void Player::byte(int v)
{
    if (v == -1 || v == -2) reset(v == -1);
    else receive_byte(static_cast<uint8_t>(v));
}

void Player::reset(bool held)
{
    if (held) {
        stop(~0u);
        in_reset_ = true;
        return;
    }
    if (!in_reset_) return;
    in_reset_ = false;
    have_high_ = false;
    expect_volume_ = -2;
    master_ = 255;
    for (int &c : chan_vol_) c = 255;
    since_reset_ = 0;
    bypassed_ = false;
}

void Player::receive_byte(uint8_t byte)
{
    if (in_reset_) return;
    if (awaiting_boot_byte()) {
        bypassed_ = true;  // the power-on test skipped
        return;
    }
    if (!have_high_) {
        high_ = byte;
        have_high_ = true;
        return;
    }
    have_high_ = false;
    command(high_ << 8 | byte);
}

void Player::command(int code)
{
    const uint16_t w = static_cast<uint16_t>(code);
    stats_.commands++;
    if (expect_volume_ != -2) {  // the volume word: vv and its complement
        const int v = w >> 8;
        if ((w & 0xFF) == (~v & 0xFF)) {
            if (expect_volume_ < 0) master_ = v;
            else if (expect_volume_ < kChannels) chan_vol_[expect_volume_] = v;
            stats_.volumes++;
        }
        expect_volume_ = -2;
        return;
    }
    if (w == 0x55AA) {
        expect_volume_ = -1;
        return;
    }
    if (w >= 0x55AB && w < 0x55AB + 8) {
        expect_volume_ = w - 0x55AB;
        return;
    }
    if (w == 0) {
        stop(~0u);
        stats_.stops++;
        return;
    }
    if (const auto s = stop_masks_.find(w); s != stop_masks_.end()) {
        stop(s->second);
        stats_.stops++;
        return;
    }
    if (w == 999) return;  // the revision request: the reply is the game's business (the core answers it)
    const auto e = entries_.find(w);
    if (e == entries_.end()) {
        stats_.unknown[w]++;
        return;
    }
    start(e->second.channel, e->second);
}

void Player::render(int16_t *out, int frames)
{
    auto sample = [](const Voice &v, long i, int c) -> float {
        const Wave &w = *v.wave;
        if (v.loop_start >= 0 && i >= v.loop_end) i = v.loop_start + (i - v.loop_end);
        if (i < 0 || static_cast<size_t>(i) >= w.frames()) return 0;
        return w.samples[static_cast<size_t>(i) * w.channels + (c < w.channels ? c : 0)];
    };
    const float gm = board_master_ ? static_cast<float>(vol_master_[master_]) / 65536.0f : volume_;
    for (int k = 0; k < frames; k++) {
        float l = 0, r = 0;
        if (since_reset_ >= 0 && ++since_reset_ == static_cast<long>(out_rate_) * 2600 / 1000) {
            if (!bypassed_ && !in_reset_ && boot_file_ >= 0) {  // the power-up tone, on the last channel
                Entry e;
                e.file = boot_file_;
                start(kChannels - 1, e);
            }
            since_reset_ = -1;
        }
        for (int c = 0; c < kChannels; c++) {
            Voice &v = voice_[c];
            if (!v.wave) continue;
            if (v.delay > 0) {
                v.delay--;
                continue;
            }
            const long i = static_cast<long>(v.pos);
            const float t = static_cast<float>(v.pos - static_cast<double>(i));
            const float g = static_cast<float>(vol_channel_[chan_vol_[c]]) / 65536.0f;
            l += g * ((1 - t) * sample(v, i, 0) + t * sample(v, i + 1, 0));
            r += g * ((1 - t) * sample(v, i, 1) + t * sample(v, i + 1, 1));
            v.pos += v.step;
            if (v.loop_start >= 0) {
                while (v.pos >= static_cast<double>(v.loop_end)) v.pos -= static_cast<double>(v.loop_end - v.loop_start);
            } else if (v.pos >= static_cast<double>(v.wave->frames())) {
                v.wave = nullptr;
            }
        }
        l = limit(l * gm);
        r = limit(r * gm);
        out[2 * k] = static_cast<int16_t>(std::clamp(l, -32768.0f, 32767.0f));
        out[2 * k + 1] = static_cast<int16_t>(std::clamp(r, -32768.0f, 32767.0f));
    }
}

}  // namespace wwf::audio

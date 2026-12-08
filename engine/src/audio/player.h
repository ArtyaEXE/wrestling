// The engine's sound: what the arcade's sound board did with the game's command words, played from files.
//
// The game sends 16-bit commands (orig/DCSSOUND.ASM picks the channel and tracks priorities itself). The board's
// channels: 0 music, 1 to 4 effects and speech, 5 the crowd (CROWD_BOO.. 2048-2065: dcsrip finds no channel 0-4 that
// silences them, table channel -1; the select screens fade channel 5 with 55AB+5); a new sound replaces what its
// channel was playing. The
// table (sounds.txt, from tools/dcs/dcsrip run once on the sound ROMs) says what each command does:
//   rate R                                  sample rate of the times below
//   sound CODE CH FILE DELAY LOOP_START LOOP_LEN   play FILE on channel CH after DELAY samples (loop: -1 = once)
//   stop CODE CH...                         CODE stops those channels
//   volume master G0..G255 / volume channel G0..G255   gain (x 65536) of each volume value
// Command 0000 stops everything; 55AA then vvXX sets the master volume vv (XX = ~vv), 55AB+c then vvXX channel c's.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace wwf::audio {

constexpr int kChannels = 6;
constexpr int kCrowdChannel = 5;

struct Wave {
    int rate = 0, channels = 0;
    std::vector<int16_t> samples;  // interleaved
    size_t frames() const { return channels ? samples.size() / static_cast<size_t>(channels) : 0; }
};

// 16-bit PCM WAV (mono or stereo); false with a message.
bool load_wav(const std::string &path, Wave &out, std::string &error);

class Player {
public:
    // Reads DIR/sounds.txt; the files load on first use.
    bool open(const std::string &dir, int out_rate, std::string &error);
    bool is_open() const { return !entries_.empty(); }
    // A byte the game writes to the board (-1 / -2: its reset line asserted / released). The board takes bytes in
    // pairs, high first, into command words - except the first byte within 270 ms of a reset, which skips its power-on
    // test (no replies, no tone); without it the board plays its power-up tone 2.6 s after the reset.
    void byte(int v);
    // A command word of the game.
    void command(int code);
    // The next frames of the output, stereo interleaved.
    void render(int16_t *out, int frames);
    bool has_active_voice() const;
    // The cabinet's volume. The board's master volume (55AA) is the operator's setting (ADJVOLUME, 30 of 255 from the
    // factory: about 1.4 % of full on the board's curve), there for the cabinet's amplifier; the game sends it only at
    // the board's reset and from the coin door's volume buttons - its fades use the channel volumes. So by default the
    // engine's own volume (0..1 of the board at full) takes its place; board_master: the board's own (as the core's
    // player does, for --audio-crosscheck).
    void set_volume(float v) { volume_ = v < 0 ? 0 : v > 1 ? 1 : v; }
    void set_mix(float music, float effects) { music_gain_ = music; effects_gain_ = effects; }
    float volume() const { return volume_; }
    void set_board_master(bool on) { board_master_ = on; }

    struct Stats {
        uint64_t commands = 0, started = 0, stops = 0, volumes = 0;
        std::map<uint16_t, uint64_t> unknown;  // codes the table does not know
    };
    const Stats &stats() const { return stats_; }

private:
    struct Entry {
        int channel = 0;
        int file = -1;
        long delay = 0, loop_start = -1, loop_len = 0;
    };
    struct File {
        std::string name;
        int state = 0;  // 0 not loaded, 1 loaded, -1 failed
        Wave wave;
    };
    struct Voice {
        const Wave *wave = nullptr;
        double pos = 0, step = 0;
        long delay = 0;                     // output frames before it starts
        long loop_start = -1, loop_end = 0;  // file frames
    };
    int file_index(const std::string &name);
    const Wave *wave(int file);
    void start(int ch, const Entry &e);
    void stop(unsigned mask);

    std::string dir_;
    int out_rate_ = 48000, rate_ = 31250;
    std::map<uint16_t, Entry> entries_;
    std::vector<File> files_;
    std::map<uint16_t, unsigned> stop_masks_;
    int32_t vol_master_[256] = {}, vol_channel_[256] = {};
    Voice voice_[kChannels];
    int master_ = 255, chan_vol_[kChannels] = {255, 255, 255, 255, 255, 255};
    float volume_ = 0.7f, music_gain_ = 1.0f, effects_gain_ = 1.0f;
    bool board_master_ = false;
    int expect_volume_ = -2;  // -2 none, -1 master, else the channel whose volume word comes next
    int boot_file_ = -1;
    bool in_reset_ = false, have_high_ = false, bypassed_ = false;
    uint8_t high_ = 0;
    long since_reset_ = -1;  // output frames since the reset was released (-1: long ago)
    Stats stats_;
};

}  // namespace wwf::audio

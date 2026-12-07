// WWF WrestleMania arcade on our engine.
//
//   wwf_engine [--prog DIR] [--gen DIR] [--img DIR] [--sound DIR] [--cmos FILE] [--arcade-boot]
//              [--headless FRAMES] [--input FRAME,LEN,ACTIONS]... [--save-state FRAME FILE] [--expect-gamestate N]
//
// Window keys: P1 Enter start, W A S D move, G/H/J punch/run/super punch, V/B/N kick/block/super kick.
// P2 keypad Enter start, arrows + keypad 7 8 9 / 4 5 6 (src/input.cpp); 5/6 coins.
// Esc quit, F11 full screen,
// F9 aspect 4:3 / square pixels, F10 scaling (sharp / pixel perfect / smooth), F5 scanlines, F7 quick save,
// F8 quick load, Tab (hold) fast forward. The display choices are kept in display.txt.
#include <SDL.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <map>
#include <vector>

#include "core.h"
#include "cmos_settings.h"
#include "input.h"
#include "renderer.h"
#include "script.h"
#include "audio/player.h"


namespace {

struct Options {
    wwf::CoreConfig core;
    long headless_frames = -1;
    long save_at = -1;
    std::string save_path;
    bool dev = false;  // --dev: the developer pause/step keys and the status line (the game is unchanged)
    long dev_pause_at = -1;  // --dev-pause FRAME: pause automatically there (test aid)
    long dev_steps = 0;      // --dev-step N: with --dev-pause, advance exactly N frames
    bool dev_test = false;   // --dev-test: drive the pause/F6 sequence through SDL events (test aid)
    // --snapshot FRAME FILE: the state before that frame too (as --save-state); --start-state FRAME FILE: the run
    // starts there, from that state (fastcheck: the match without the boot and attract before it)
    long snapshot_at = -1, start_at = 0;
    std::string snapshot_path, start_path;
    std::string trace_path;  // --trace FILE: "frame hash" after every frame (headless)
    std::string hash_parts_path;  // --hash-parts FILE: the game hash's pieces after every frame (test aid)
    bool trace_game = false;     // --trace-game: the traces hash the game's state (Core::game_hash)
    bool trace_visible = false;  // --trace-visible: the traces hash only what is shown and played (Core::visible_hash)
    // --compare-trace FILE: every frame's hash checked against that trace (another run's --trace); the run stops at the
    // first frame that differs, exit 3 (headless)
    std::string compare_trace_path;
    long squeeze_at = -1;    // --squeeze FRAME N: from FRAME on, N CPU instructions per frame (test aid)
    int32_t squeeze_insns = 0;
    std::string report_path;   // --report FILE: native runs and branch coverage at the end
    std::string original_blocks_path;
    std::string sync_calls_path;
    std::string gameplay_blocks_path;
    std::string profile_path;  // --dispatch-profile FILE (headless)
    std::string frame_report_path;  // --frame-report FILE: per frame, what the original still ran (headless)
    std::string blit_report_path;  // --blit-report FILE: the kinds of blits drawn (Core::blit_features, headless)
    std::string sound_dir = WWF_DEFAULT_SOUNDS;  // --sound DIR: the sounds extracted by dcsrip ("" = --no-sound)
    std::string audio_out;                       // --audio-out FILE.wav: the sound of the session (headless)
    std::string sound_log;                       // --sound-log FILE: "frame byte" per byte for the sound board (-1 / -2: reset)
    struct Shot {
        long frame;
        std::string path;
    };
    std::vector<Shot> shots;  // --shot FRAME FILE.bmp: the picture after that frame (headless)
    struct Poke {
        long frame;
        std::string addr, value;
        long period = 0;  // > 0: again every `period` frames from `frame` on
    };
    // --poke FRAME ADDR VALUE: write 32 bits of game memory before that frame (test aid, e.g. to start at a ladder
    // step). ADDR / VALUE: a number, a label, or label+number. --poke-every FROM PERIOD ADDR VALUE: the same write
    // before frame FROM and every PERIOD frames after (e.g. to keep a life total).
    std::vector<Poke> pokes;
    // --adjust FRAME N VALUE: the operator's adjustment N (AUDIT.EQU ADJ...) set before that frame, checksums
    // redone (src/cmos_settings.cpp); --custom-message FRAME TEXT: the attract mode's custom message ('|' between
    // its up to 3 lines). The game sets its adjustments up at power-on: write them after that.
    struct Setting {
        long frame;
        int adjust;        // > 0: an adjustment; 0: the custom message
        uint32_t value;
        std::string text;
    };
    std::vector<Setting> settings;
    std::vector<std::string> watches;  // --watch ADDR: print "watch ADDR frame value" whenever the 32 bits change
    long dump_at = -1;                 // --dump-ram FRAME FILE: game RAM (0x01000000.., 512 KB), COLRAM (64 KB), VRAM (512 KB), before that frame
    std::string dump_path;
    int expect_gamestate = -9999;
    wwf::InputScript script;
};

bool parse_args(int argc, char **argv, Options &o)
{
    o.core.gen_dir = WWF_DEFAULT_GEN;
#ifdef WWF_DEFAULT_PROG
    o.core.prog_dir = WWF_DEFAULT_PROG;
#endif
    o.core.img_dir = WWF_DEFAULT_IMG;
    o.core.cmos_path = "wwf.cmos";
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        const bool has1 = i + 1 < argc, has2 = i + 2 < argc;
        if (a == "--prog" && has1) o.core.prog_dir = argv[++i];
        else if (a == "--gen" && has1) o.core.gen_dir = argv[++i];
        else if (a == "--img" && has1) o.core.img_dir = argv[++i];
        else if (a == "--cmos" && has1) o.core.cmos_path = argv[++i];
        else if (a == "--arcade-boot") o.core.skip_selftest = o.core.free_play = false;  // the board's power-on
        else if (a == "--skip-selftest") o.core.skip_selftest = true;
        else if (a == "--dev") o.dev = true;
        else if (a == "--dev-pause" && has1) o.dev_pause_at = std::atol(argv[++i]);
        else if (a == "--dev-step" && has1) o.dev_steps = std::atol(argv[++i]);
        else if (a == "--dev-test") o.dev_test = true;
        else if (a == "--free-play") o.core.free_play = true;
        else if (a == "--video-crosscheck") o.core.video_crosscheck = true;
        else if (a == "--fixed-frame") o.core.fixed_frame = true;
        else if (a == "--blit-report" && has1) o.blit_report_path = argv[++i];
        else if (a == "--sound" && has1) o.sound_dir = argv[++i];
        else if (a == "--no-sound") o.sound_dir.clear();
        else if (a == "--audio-out" && has1) o.audio_out = argv[++i];
        else if (a == "--sound-log" && has1) o.sound_log = argv[++i];
        else if (a == "--no-natives") o.core.natives = false;
        else if (a == "--powerups" && has1) o.core.powerups = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 0));
        else if (a == "--trace" && has1) o.trace_path = argv[++i];
        else if (a == "--hash-parts" && has1) o.hash_parts_path = argv[++i];
        else if (a == "--trace-visible") o.trace_visible = true;
        else if (a == "--trace-game") o.trace_game = true;
        else if (a == "--compare-trace" && has1) o.compare_trace_path = argv[++i];
        else if (a == "--report" && has1) o.report_path = argv[++i];
        else if (a == "--gameplay-blocks" && has1) o.gameplay_blocks_path = argv[++i];
        else if (a == "--sync-calls" && has1) o.sync_calls_path = argv[++i];
        else if (a == "--original-blocks" && has1) o.original_blocks_path = argv[++i];
        else if (a == "--dispatch-profile" && has1) o.profile_path = argv[++i];
        else if (a == "--frame-report" && has1) o.frame_report_path = argv[++i];
        else if (a == "--combos" && has2) {
            std::string err;
            if (!o.script.set_combos(argv[i + 1], argv[i + 2], err)) {
                std::fprintf(stderr, "%s\n", err.c_str());
                return false;
            }
            i += 2;
        }
        else if (a == "--monkey" && i + 3 < argc) {
            o.script.set_monkey(static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 0)), std::atol(argv[i + 2]),
                                std::atoi(argv[i + 3]));
            i += 3;
        }
        else if (a == "--squeeze" && has2) {
            o.squeeze_at = std::atol(argv[i + 1]);
            o.squeeze_insns = static_cast<int32_t>(std::atol(argv[i + 2]));
            i += 2;
        }
        else if (a == "--shot" && has2) {
            o.shots.push_back({std::atol(argv[i + 1]), argv[i + 2]});
            i += 2;
        }
        else if (a == "--poke" && i + 3 < argc) {
            o.pokes.push_back({std::atol(argv[i + 1]), argv[i + 2], argv[i + 3]});
            i += 3;
        }
        else if (a == "--adjust" && i + 3 < argc) {
            o.settings.push_back({std::atol(argv[i + 1]), std::atoi(argv[i + 2]),
                                  static_cast<uint32_t>(std::strtoul(argv[i + 3], nullptr, 0)), ""});
            i += 3;
        }
        else if (a == "--custom-message" && has2) {
            o.settings.push_back({std::atol(argv[i + 1]), 0, 0, argv[i + 2]});
            i += 2;
        }
        else if (a == "--dip-on" && has1) o.core.dip_on = static_cast<uint16_t>(o.core.dip_on | (1u << std::atoi(argv[++i])));
        else if (a == "--poke-every" && i + 4 < argc) {
            o.pokes.push_back({std::atol(argv[i + 1]), argv[i + 3], argv[i + 4], std::atol(argv[i + 2])});
            i += 4;
        }
        else if (a == "--watch" && has1) o.watches.push_back(argv[++i]);
        else if (a == "--dump-ram" && has2) {
            o.dump_at = std::atol(argv[i + 1]);
            o.dump_path = argv[i + 2];
            i += 2;
        }
        else if (a == "--headless" && has1) o.headless_frames = std::atol(argv[++i]);
        else if (a == "--expect-gamestate" && has1) o.expect_gamestate = std::atoi(argv[++i]);
        else if (a == "--save-state" && has2) {
            o.save_at = std::atol(argv[i + 1]);
            o.save_path = argv[i + 2];
            i += 2;
        } else if (a == "--snapshot" && has2) {
            o.snapshot_at = std::atol(argv[i + 1]);
            o.snapshot_path = argv[i + 2];
            i += 2;
        } else if (a == "--start-state" && has2) {
            o.start_at = std::atol(argv[i + 1]);
            o.start_path = argv[i + 2];
            i += 2;
        } else if (a == "--input" && has1) {
            std::string err;
            if (!o.script.add(argv[++i], err)) {
                std::fprintf(stderr, "%s\n", err.c_str());
                return false;
            }
        } else {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            return false;
        }
    }
    return true;
}

bool write_native_report(const std::string &path, const std::string &report)
{
    if (path.empty()) return true;
    FILE *file = std::fopen(path.c_str(), "w");
    if (file) {
        const bool written = std::fputs(report.c_str(), file) >= 0;
        if (std::fclose(file) == 0 && written) return true;
    }
    std::fprintf(stderr, "cannot write %s\n", path.c_str());
    return false;
}

bool save_bmp(const std::string &path, const uint32_t *argb)
{
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(const_cast<uint32_t *>(argb), wwf::kScreenW, wwf::kScreenH, 32,
                                                        wwf::kScreenW * 4, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return false;
    const bool ok = SDL_SaveBMP(s, path.c_str()) == 0;
    SDL_FreeSurface(s);
    return ok;
}

// "label", "label+N" or a number (0x... allowed); false if the label is unknown.
bool resolve(const wwf::Core &core, const std::string &expr, uint32_t &out)
{
    const size_t plus = expr.find('+');
    const std::string head = expr.substr(0, plus);
    const uint32_t add = plus == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(expr.c_str() + plus + 1, nullptr, 0));
    if (!head.empty() && (std::isdigit(static_cast<unsigned char>(head[0])) || head[0] == '-')) {
        out = static_cast<uint32_t>(std::strtoul(head.c_str(), nullptr, 0)) + add;
        return true;
    }
    const uint32_t a = core.symbol(head.c_str());
    out = a + add;
    return a != 0;
}

// Runs a fixed number of frames as fast as possible, with scripted input only (tests, reference comparisons).
// The sound of each game frame: the core's sound commands to the player, then exactly this frame's share of output
// samples (rate / 54.7068 Hz, the fraction carried over), so the sound follows the game frame by frame.
struct FrameAudio {
    wwf::audio::Player player;
    int rate = 48000;
    double carry = 0;
    std::vector<int16_t> buf;
    std::string error;
    long frames = 0;
    bool open(const Options &o)
    {
        if (o.sound_dir.empty()) return false;
        std::string err;
        if (!player.open(o.sound_dir, rate, err)) {
            std::fprintf(stderr, "no sound: %s\n", err.c_str());
            return false;
        }
        return true;
    }
    const std::vector<int16_t> &frame(const std::vector<wwf::audio::SoundEvent> &events)
    {
        for (auto event : events) player.event(event);
        carry += rate / wwf::kArcadeHz;
        const int n = static_cast<int>(carry);
        carry -= n;
        buf.resize(static_cast<size_t>(n) * 2);
        player.render(buf.data(), n);
        frames++;
        return buf;
    }
    void report() const
    {
        const auto &s = player.stats();
        std::printf("sound: %llu commands, %llu sounds started, %llu stops, %llu volume words, %zu unknown codes",
                    static_cast<unsigned long long>(s.commands), static_cast<unsigned long long>(s.started),
                    static_cast<unsigned long long>(s.stops), static_cast<unsigned long long>(s.volumes),
                    s.unknown.size());
        for (const auto &[code, n] : s.unknown) std::printf(" %04X(%llu)", code, static_cast<unsigned long long>(n));
        std::printf("\n");
    }
};

bool write_wav(const std::string &path, const std::vector<int16_t> &pcm, int rate)
{
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const uint32_t data = static_cast<uint32_t>(pcm.size() * 2);
    auto u32 = [f](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [f](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36 + data);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);
    u16(2);
    u32(static_cast<uint32_t>(rate));
    u32(static_cast<uint32_t>(rate) * 4);
    u16(4);
    u16(16);
    std::fwrite("data", 1, 4, f);
    u32(data);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    return std::fclose(f) == 0;
}

int run_headless(const Options &o, wwf::Core &core)
{
    FrameAudio audio;
    const bool sound = !o.audio_out.empty() && audio.open(o);
    std::vector<int16_t> pcm;
    FILE *slog = o.sound_log.empty() ? nullptr : std::fopen(o.sound_log.c_str(), "w");
    if (!o.original_blocks_path.empty()) core.enable_original_block_profile();
    if (!o.sync_calls_path.empty()) core.enable_sync_call_profile();
    if (!o.gameplay_blocks_path.empty() && (!o.start_path.empty() || !core.enable_gameplay_block_profile())) {
        std::fprintf(stderr, "gameplay block profiling requires power-on and the game entry symbols\n");
        return 2;
    }
    if (!o.profile_path.empty() || !o.frame_report_path.empty()) core.enable_dispatch_profile();
    FILE *frep = o.frame_report_path.empty() ? nullptr : std::fopen(o.frame_report_path.c_str(), "w");
    if (!o.frame_report_path.empty() && !frep) {
        std::fprintf(stderr, "cannot write %s\n", o.frame_report_path.c_str());
        return 1;
    }
    std::map<int, std::pair<long, long>> frames_by_state;  // GAMSTATE -> (frames, of them run natively only)
    FILE *trace = o.trace_path.empty() ? nullptr : std::fopen(o.trace_path.c_str(), "w");
    if (!o.trace_path.empty() && !trace) {
        std::fprintf(stderr, "cannot write %s\n", o.trace_path.c_str());
        return 1;
    }
    FILE *parts = o.hash_parts_path.empty() ? nullptr : std::fopen(o.hash_parts_path.c_str(), "w");
    if (!o.hash_parts_path.empty() && !parts) {
        std::fprintf(stderr, "cannot write %s\n", o.hash_parts_path.c_str());
        return 1;
    }
    long first_ref_frame = 0;
    std::vector<unsigned long long> ref_hashes;  // --compare-trace: the reference's hash per frame
    if (!o.compare_trace_path.empty()) {
        FILE *rf = std::fopen(o.compare_trace_path.c_str(), "r");
        if (!rf) {
            std::fprintf(stderr, "cannot read %s\n", o.compare_trace_path.c_str());
            return 1;
        }
        long fr;
        unsigned long long h;
        while (std::fscanf(rf, "%ld %llx", &fr, &h) == 2) {
            if (ref_hashes.empty()) first_ref_frame = fr;
            if (fr < 0 || fr - first_ref_frame != static_cast<long>(ref_hashes.size())) break;
            ref_hashes.push_back(h);
        }
        std::fclose(rf);
    }
    std::vector<uint32_t> watch_addr(o.watches.size()), watch_last(o.watches.size(), 0xDEADBEEFu);
    for (size_t k = 0; k < o.watches.size(); k++)
        if (!resolve(core, o.watches[k], watch_addr[k])) return 1;
    if (!o.start_path.empty() && !core.load_state(o.start_path)) {
        std::fprintf(stderr, "cannot load state %s\n", o.start_path.c_str());
        return 1;
    }
    for (long f = o.start_at; f < o.headless_frames; f++) {
        if (f == o.snapshot_at && !core.save_state(o.snapshot_path)) {
            std::fprintf(stderr, "cannot save state to %s\n", o.snapshot_path.c_str());
            return 1;
        }
        for (size_t k = 0; k < o.watches.size(); k++) {
            const uint32_t v = core.peek32(watch_addr[k]);
            if (v != watch_last[k]) std::printf("watch %s frame %ld = 0x%08X\n", o.watches[k].c_str(), f, v);
            watch_last[k] = v;
        }
        if (f == o.save_at && !core.save_state(o.save_path)) {
            std::fprintf(stderr, "cannot save state to %s\n", o.save_path.c_str());
            return 1;
        }
        if (f == o.dump_at) {  // byte k of the file = bits 8k.. of RAM: address 0x01000000 + 8k
            FILE *d = std::fopen(o.dump_path.c_str(), "wb");
            for (uint32_t a = 0x01000000u; d && a < 0x01400000u; a += 32) {
                const uint32_t v = core.peek32(a);
                std::fwrite(&v, 4, 1, d);
            }
            for (uint32_t a = 0x01880000u; d && a < 0x01900000u; a += 32) {  // then the palette (COLRAM)
                const uint32_t v = core.peek32(a);
                std::fwrite(&v, 4, 1, d);
            }
            for (uint32_t a = 0; d && a < 0x00400000u; a += 32) {  // then the screen memory (VRAM)
                const uint32_t v = core.peek32(a);
                std::fwrite(&v, 4, 1, d);
            }
            if (d) std::fclose(d);
        }
        if (f == o.squeeze_at) core.set_frame_insns(o.squeeze_insns);
        for (const Options::Setting &st : o.settings) {
            if (st.frame != f) continue;
            std::string err;
            if (!(st.adjust > 0 ? wwf::cmos_set_adjust(core, st.adjust, st.value, err)
                                : wwf::cmos_set_message(core, st.text, err))) {
                std::fprintf(stderr, "frame %ld: %s\n", f, err.c_str());
                return 1;
            }
        }
        for (const Options::Poke &p : o.pokes) {
            if (p.period > 0 ? f < p.frame || (f - p.frame) % p.period != 0 : p.frame != f) continue;
            uint32_t addr = 0, value = 0;
            if (!resolve(core, p.addr, addr) || !resolve(core, p.value, value)) {
                std::fprintf(stderr, "--poke: unknown label in %s %s\n", p.addr.c_str(), p.value.c_str());
                return 1;
            }
            core.poke32(addr, value);
        }
        wwf::ArcadeInput in;
        o.script.apply(f, in);
        if (!core.step(in)) {
            std::fprintf(stderr, "%s\n", core.error().c_str());
            if (trace) std::fclose(trace);
            return 1;
        }
        const auto sound_events = core.take_sound_events();
        if (slog) for (auto event : sound_events)
            event.write_port_bytes([&](int value) { std::fprintf(slog, "%ld %d\n", f, value); });
        if (sound) {
            const auto &b = audio.frame(sound_events);
            if (!o.audio_out.empty()) pcm.insert(pcm.end(), b.begin(), b.end());
            if (!audio.error.empty()) {
                std::fprintf(stderr, "%s\n", audio.error.c_str());
                return 1;
            }
        }
        if (parts) {
            const wwf::Core::GameHashParts hp = core.game_hash_parts();
            std::fprintf(parts, "%ld %016llx %016llx %016llx %016llx %016llx %016llx\n", f,
                         static_cast<unsigned long long>(hp.ram), static_cast<unsigned long long>(hp.cmos),
                         static_cast<unsigned long long>(hp.screen_row), static_cast<unsigned long long>(hp.sound),
                         static_cast<unsigned long long>(hp.colram), static_cast<unsigned long long>(hp.fb));
        }
        if (trace)
            std::fprintf(trace, "%ld %016llx\n", f,
                         static_cast<unsigned long long>(o.trace_game      ? core.game_hash()
                                                         : o.trace_visible ? core.visible_hash()
                                                                           : core.state_hash()));
        if (!o.compare_trace_path.empty()) {
            const unsigned long long h =
                o.trace_game ? core.game_hash() : o.trace_visible ? core.visible_hash() : core.state_hash();
            const auto index = static_cast<size_t>(f - first_ref_frame);
            if (f < first_ref_frame || index >= ref_hashes.size() || ref_hashes[index] != h) {
                std::fprintf(stderr, "trace differs from %s at frame %ld\n", o.compare_trace_path.c_str(), f);
                if (trace) std::fclose(trace);
                return 3;
            }
        }
        if (frep) {
            const wwf::Core::FrameOriginal fo = core.take_frame_original();
            auto &st = frames_by_state[core.game_state()];
            st.first++;
            if (fo.total == 0) st.second++;
            std::fprintf(frep, "%ld %d %llu %s %llu %s\n", f, core.game_state(), static_cast<unsigned long long>(fo.total),
                         fo.total ? fo.top_name.c_str() : "-", static_cast<unsigned long long>(fo.top),
                         fo.total ? fo.all.c_str() : "-");
        }
        for (const Options::Shot &s : o.shots)
            if (s.frame == f && !save_bmp(s.path, core.frame_argb()))
                std::fprintf(stderr, "cannot write %s\n", s.path.c_str());
    }
    if (trace) std::fclose(trace);
    if (parts) std::fclose(parts);
    if (slog) std::fclose(slog);
    if (sound) {
        audio.report();
        if (!o.audio_out.empty() && !write_wav(o.audio_out, pcm, audio.rate))
            std::fprintf(stderr, "cannot write %s\n", o.audio_out.c_str());
    }
    if (frep) {
        for (const auto &[st, n] : frames_by_state)
            std::fprintf(frep, "# GAMSTATE %d: %ld frames, %ld run natively only\n", st, n.first, n.second);
        std::fclose(frep);
    }
    if (!o.gameplay_blocks_path.empty() && !core.write_gameplay_block_profile(o.gameplay_blocks_path)) {
        std::fprintf(stderr, "cannot write gameplay block profile %s\n", o.gameplay_blocks_path.c_str());
        return 2;
    }
    if (!o.sync_calls_path.empty() && !core.write_sync_call_profile(o.sync_calls_path)) {
        std::fprintf(stderr, "cannot write synchronous call profile to %s\n", o.sync_calls_path.c_str());
        return 1;
    }
    if (!o.original_blocks_path.empty() && !core.write_original_block_profile(o.original_blocks_path)) {
        std::fprintf(stderr, "cannot write original block profile %s\n", o.original_blocks_path.c_str());
        return 2;
    }
    if (!o.profile_path.empty() && !core.write_dispatch_profile(o.profile_path))
        std::fprintf(stderr, "cannot write %s\n", o.profile_path.c_str());
    const std::string report = core.native_report();
    std::printf("blits %llu\n", static_cast<unsigned long long>(core.blit_count()));
    std::printf("GAMSTATE %d, frames %llu\n%s", core.game_state(), static_cast<unsigned long long>(core.frame_count()),
                report.c_str());
    if (!o.blit_report_path.empty()) {
        FILE *bf = std::fopen(o.blit_report_path.c_str(), "w");
        if (!bf) {
            std::fprintf(stderr, "cannot write %s\n", o.blit_report_path.c_str());
            return 1;
        }
        std::fputs(core.blit_features().c_str(), bf);
        std::fclose(bf);
    }
    if (!write_native_report(o.report_path, report)) return 1;
    if (o.expect_gamestate != -9999 && core.game_state() != o.expect_gamestate) {
        std::fprintf(stderr, "expected GAMSTATE %d\n", o.expect_gamestate);
        return 1;
    }
    return 0;
}

int run_window(const Options &o, wwf::Core &core)
{
    if (!o.start_path.empty() && !core.load_state(o.start_path)) {
        std::fprintf(stderr, "cannot load state %s\n", o.start_path.c_str());
        return 1;
    }
    wwf::Renderer ren;
    std::string err;
    if (!ren.open("WWF WrestleMania - engine", wwf::kScreenW, wwf::kScreenH, 1280, 960, err, "display.txt")) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::printf("renderer: %s, logic %.4f Hz\n", ren.renderer_name(), wwf::kArcadeHz);
    FrameAudio audio;
    SDL_AudioDeviceID dev = 0;
    if (audio.open(o)) {
        SDL_AudioSpec want{}, have{};
        want.freq = audio.rate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (dev) SDL_PauseAudioDevice(dev, 0);
        else std::fprintf(stderr, "no sound device: %s\n", SDL_GetError());
    }
    // at most this much sound waits in the device's queue (more - fast forward, a stall - is dropped)
    const Uint32 max_queued = static_cast<Uint32>(audio.rate * 4 * 15 / 100);

    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    const double step_s = 1.0 / wwf::kArcadeHz;
    Uint64 last = SDL_GetPerformanceCounter();
    const Uint64 start = last;
    double acc = 0, step_time = 0;
    long steps = 0, shown = 0;
    bool paused = false, step_once = false, dev_pause_done = false;  // --dev
    long dev_steps_left = o.dev_steps;
    bool running = true;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = false;
            if (e.type == SDL_KEYDOWN && !e.key.repeat && o.dev && paused && e.key.keysym.sym == SDLK_F6) {
                step_once = true;  // dev: one frame per key press, only while paused (no auto-repeat)
                continue;
            }
            if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                switch (e.key.keysym.sym) {
                case SDLK_ESCAPE: running = false; break;
                case SDLK_F11: ren.toggle_fullscreen(); break;
                case SDLK_MINUS:
                case SDLK_EQUALS:
                    audio.player.set_volume(audio.player.volume() + (e.key.keysym.sym == SDLK_MINUS ? -0.1f : 0.1f));
                    std::printf("volume %d%%\n", static_cast<int>(audio.player.volume() * 100 + 0.5f));
                    break;
                case SDLK_F9: ren.toggle_aspect(); break;
                case SDLK_F10: ren.cycle_filter(); break;
                case SDLK_F5: ren.toggle_scanlines(); break;
                case SDLK_F7: std::printf("quick save: %s\n", core.save_state("quick.state") ? "ok" : "failed"); break;
                case SDLK_SPACE: if (o.dev) paused = !paused; break;  // dev: freeze the match
                case SDLK_F8: std::printf("quick load: %s\n", core.load_state("quick.state") ? "ok" : "failed"); break;
                default: break;
                }
            }
        }
        if (o.dev && o.dev_test) {
            // The scripted key sequence goes through SDL's own queue, so the real handlers see events.
            const auto push_key = [](SDL_Keycode key, bool repeat) {
                SDL_Event ev{};
                ev.type = SDL_KEYDOWN;
                ev.key.keysym.sym = key;
                ev.key.repeat = repeat ? 1 : 0;
                SDL_PushEvent(&ev);
            };
            if (shown == 40) {
                push_key(SDLK_SPACE, false);
                std::printf("dev-test: Space -> pause\n");
            } else if (shown == 70) {
                push_key(SDLK_F6, false);
                std::printf("dev-test: F6 press -> one frame\n");
            } else if (shown == 100) {
                for (int k = 0; k < 8; ++k) push_key(SDLK_F6, true);
                std::printf("dev-test: F6 held (8 auto-repeats)\n");
            } else if (shown == 160) {
                push_key(SDLK_F6, false);
                std::printf("dev-test: F6 press -> one frame\n");
            } else if (shown == 200) {
                push_key(SDLK_SPACE, false);
                std::printf("dev-test: Space -> resume\n");
            } else if (shown == 240) {
                std::printf("dev-test: done\n");
            }
        }
        const Uint64 now = SDL_GetPerformanceCounter();
        double dt = static_cast<double>(now - last) / freq;
        last = now;
        if (dt > 0.25) dt = 0.25;  // after a stall (window drag, breakpoint): do not try to catch up
        const bool fast = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_TAB] != 0;
        acc += fast ? dt * 4 : dt;
        int n = 0;
        if (o.dev && paused) acc = 0;  // the clock runs, the game does not
        const auto run_frame = [&](wwf::ArcadeInput in) -> bool {
            o.script.apply(static_cast<long>(core.frame_count()), in);
            const Uint64 t0 = SDL_GetPerformanceCounter();
            if (!core.step(in)) {
                std::fprintf(stderr, "%s\n", core.error().c_str());
                return false;
            }
            step_time += static_cast<double>(SDL_GetPerformanceCounter() - t0) / freq;
            const auto sound_events = core.take_sound_events();
            if (dev) {
                const auto &b = audio.frame(sound_events);
                if (SDL_GetQueuedAudioSize(dev) < max_queued)
                    SDL_QueueAudio(dev, b.data(), static_cast<Uint32>(b.size() * sizeof b[0]));
            }
            steps++;
            return true;
        };
        const auto dev_status = [&]() {
            // The developer status line: frame, both inputs, health, the fighters' mode and animation.
            wwf::ArcadeInput cur = wwf::read_keyboard();
            const auto life = core.symbol("life_data");
            const auto table = core.symbol("process_ptrs");
            uint32_t fighter[2] = {};
            unsigned fighter_num[2] = {0, 1};
            for (unsigned pid = 0, found = 0; pid < 16 && found < 2; ++pid) {
                const auto base = core.peek32(table + pid * 0x20);  // 32 bytes per process_ptrs entry
                if (!base || base < 0x01000000u || base >= 0x01100000u) continue;
                // The player processes sit first in the table; PLYRNUM is 0 for P1 and 2 for P2 here.
                const auto number = core.peek32(base + 0x580) & 0xFFFF;
                if (number < 4) {
                    fighter[found] = base;
                    fighter_num[found] = number;
                    ++found;
                }
            }
            const auto health = [&](unsigned i) {
                return fighter[i] ? core.peek32(life + fighter_num[i] * 0x40) & 0xFFFF : 0;
            };
            const auto field = [&](unsigned i, uint32_t offset) {
                return fighter[i] ? core.peek32(fighter[i] + offset) & 0xFFFF : 0;
            };
            char status[320];
            std::snprintf(status, sizeof status,
                          "DEV f%ld %s | P1 %04X P2 %04X | HP %u:%u | F1 mode %04X anim %04X | F2 mode %04X anim %04X",
                          static_cast<long>(core.frame_count()), paused ? "PAUSED" : "RUN", cur.player[0], cur.player[1],
                          health(0), health(1), field(0, 0x5C0), field(0, 0x660), field(1, 0x5C0), field(1, 0x660));
            return std::string(status);
        };
        if (o.dev && !dev_pause_done && o.dev_pause_at >= 0 && static_cast<long>(core.frame_count()) >= o.dev_pause_at) {
            dev_pause_done = true;
            paused = true;
            std::printf("dev: paused at frame %ld\n", static_cast<long>(core.frame_count()));
        }
        if (o.dev && paused) {
            if (step_once) {
                if (!run_frame(wwf::read_keyboard())) return 1;  // dev: one frame per N, then frozen again
                step_once = false;
                std::printf("dev: %s\n", dev_status().c_str());
            }
            if (dev_steps_left > 0) {
                for (long k = 0; k < dev_steps_left; ++k) {
                    if (!run_frame(wwf::read_keyboard())) return 1;
                    std::printf("dev: %s\n", dev_status().c_str());
                }
                dev_steps_left = 0;
            }
        } else {
            while (acc >= step_s && n < 8) {
                if (!run_frame(wwf::read_keyboard())) return 1;
                acc -= step_s;
                n++;
            }
        }
        if (n == 8) acc = 0;
        ren.present(core.frame_argb());
        shown++;
        if (o.dev) SDL_SetWindowTitle(ren.window(), dev_status().c_str());
    }
    const double wall = static_cast<double>(SDL_GetPerformanceCounter() - start) / freq;
    std::printf("ran %.1f s: %ld game frames (%.2f per second, arcade %.2f), %ld shown, game logic %.3f ms per frame\n",
                wall, steps, steps / wall, wwf::kArcadeHz, shown, steps ? step_time * 1000.0 / steps : 0.0);
    if (dev) {
        audio.report();
        SDL_CloseAudioDevice(dev);
    }
    return 0;
}

}  // namespace

int main(int argc, char **argv)
{
    Options o;
    if (!parse_args(argc, argv, o)) return 2;
    if (o.headless_frames < 0 && SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    int rc;
    {
        wwf::Core core;
        std::string err;
        if (!core.init(o.core, err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        if (o.headless_frames >= 0) {
            rc = run_headless(o, core);
        } else {
            if (!o.sync_calls_path.empty()) core.enable_sync_call_profile();
            rc = run_window(o, core);
            if (!o.sync_calls_path.empty() && !core.write_sync_call_profile(o.sync_calls_path)) {
                std::fprintf(stderr, "cannot write synchronous call profile to %s\n", o.sync_calls_path.c_str());
                rc = 1;
            }
            auto report = "GAMSTATE " + std::to_string(core.game_state()) + ", frames " +
                          std::to_string(core.frame_count()) + "\n" + core.native_report();
            if (!core.error().empty()) report += core.error() + "\n";
            std::printf("%s", report.c_str());
            if (!write_native_report(o.report_path, report)) rc = 1;
        }
    }  // the core saves the CMOS here
    if (o.headless_frames < 0) SDL_Quit();
    return rc;
}

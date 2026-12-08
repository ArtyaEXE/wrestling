// WWF WrestleMania arcade on our engine.
//
//   wwf_engine [--gen DIR] [--img DIR] [--cmos FILE] [--arcade-boot]
//              [--headless FRAMES] [--input FRAME,LEN,ACTIONS]... [--save-state FRAME FILE] [--expect-gamestate N]
//
// Window keys: P1 Enter start, W A S D + G H J / V B N; P2 keypad Enter start, arrows + keypad 7 8 9 / 4 5 6
// (src/input.cpp); 5/6 coins;
// Esc pauses an experimental match, F11 full screen,
// F9 aspect 4:3 / square pixels, F10 scaling (sharp / pixel perfect / smooth), F5 scanlines, F12 picture 16:9 / 4:3, F7 quick save,
// F8 quick load, Tab (hold) fast forward. The display choices are kept in display.txt.
#include <SDL.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <string>
#include <map>
#include <vector>
#include <chrono>
#include <thread>

#include "core.h"
#include "coop_log.h"
#include "cmos_settings.h"
#include "front_menu.h"
#include "picture_layout.h"
#include "video/screen.h"
#include <algorithm>
#include "input.h"
#include "renderer.h"
#include "script.h"
#include "audio/player.h"
#ifdef WWF_FRONT_MENU
#include "coop.h"
#include "coop_lobby.h"
#endif


namespace {

enum SessionExit { open_coop = 20, open_local = 21 };
struct Options {
    std::string executable;
    std::string coop_test_role;
    bool front_menu = false;
    bool safe_video = false;  // --safe-video: one run in a visible default window, display.txt untouched
    bool no_training = false;  // --no-training: the natives comparisons keep the original solo prompt
    bool dev = false;  // --dev: the developer pause/step keys and the status line (the game is unchanged)
    long dev_pause_at = -1;  // --dev-pause FRAME: pause automatically there (test aid)
    long dev_steps = 0;      // --dev-step N: with --dev-pause, advance exactly N frames
    bool dev_test = false;   // --dev-test: drive the pause/F6 sequence through SDL events (test aid)
    wwf::CoreConfig core;
    long headless_frames = -1;
    long save_at = -1;
    std::string save_path;
    // --snapshot FRAME FILE: the state before that frame too (as --save-state); --start-state FRAME FILE: the run
    // starts there, from that state (fastcheck: the match without the boot and attract before it)
    long snapshot_at = -1, start_at = 0;
    std::string snapshot_path, start_path;
    // --load-at FRAME FILE: the quick-load key (F8) applied at that frame in a headless run (test aid: the same
    // Core::load_state path, for the pictures right after a load in a match).
    long load_at = -1;
    std::string load_path;
    std::string trace_path;  // --trace FILE: "frame hash" after every frame (headless)
    std::string hash_parts_path;  // --hash-parts FILE: the game hash's pieces after every frame (test aid)
    bool trace_game = false;     // --trace-game: the traces hash the game's state (Core::game_hash)
    bool trace_visible = false;  // --trace-visible: the traces hash only what is shown and played (Core::visible_hash)
    // --compare-trace FILE: every frame's hash checked against that trace (another run's --trace); the run stops at the
    // first frame that differs, exit 3 (headless)
    std::string compare_trace_path;
    long squeeze_at = -1;    // --squeeze FRAME N: from FRAME on, N CPU instructions per frame (test aid)
    int32_t squeeze_insns = 0;
    std::string report_path;   // --report FILE: native runs and branch coverage at the end (headless)
    std::string original_blocks_path;
    std::string gameplay_blocks_path;
    std::string sync_calls_path;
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
    // --shot-wide FRAME FILE.bmp: the wide picture after that frame (headless; the arena's own frame, video/screen.h)
    std::vector<Shot> shots_wide;
    // --picture-rect WxH: print where the classic and the wide picture go in that output (picture_layout.h), no window
    std::string picture_rect;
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
    o.executable = argv[0];
    o.core.gen_dir = WWF_DEFAULT_GEN;
#ifdef WWF_DEFAULT_PROG
    o.core.prog_dir = WWF_DEFAULT_PROG;
#endif
    o.core.img_dir = WWF_DEFAULT_IMG;
    o.core.cmos_path = "wwf.cmos";
#ifdef WWF_UNLIMITED_SELECT_DEFAULT
    o.core.unlimited_select = true;
#endif
#ifdef WWF_FRONT_MENU
    const auto data = std::filesystem::path(argv[0]).parent_path() / "data";
    if (std::filesystem::is_regular_file(data / "program/rom.bin")) {
        o.core.prog_dir = (data / "program").string();
        o.core.gen_dir = (data / "gen").string();
        o.core.img_dir = (data / "images").string();
        o.sound_dir = (data / "sounds").string();
    }
    const auto default_images = o.core.img_dir;
#endif
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        const bool has1 = i + 1 < argc, has2 = i + 2 < argc;
        if (a == "--prog" && has1) o.core.prog_dir = argv[++i];
        else if (a == "--gen" && has1) o.core.gen_dir = argv[++i];
        else if (a == "--img" && has1) o.core.img_dir = argv[++i];
        else if (a == "--cmos" && has1) o.core.cmos_path = argv[++i];
        else if (a == "--arcade-boot") o.core.skip_selftest = o.core.free_play = false;  // the board's power-on
        else if (a == "--skip-selftest") o.core.skip_selftest = true;
        else if (a == "--safe-video") o.safe_video = true;
        else if (a == "--no-training") o.no_training = true;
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
        else if (a == "--unlimited-select") o.core.unlimited_select = true;
#ifdef WWF_FRONT_MENU
        else if (a == "--main-menu") o.front_menu = true;
        else if (a == "--coop-lobby") { o.core.private_coop = true; o.front_menu = true; }
        else if (a == "--coop-host" || a == "--coop-lan-host" || a == "--coop-partner" || (a == "--coop-join" && has1)) {
            if (a == "--coop-join") o.coop_test_role = argv[++i];
            else if (a == "--coop-partner") o.coop_test_role = "partner";
            else o.coop_test_role = a == "--coop-host" ? "host" : "lan-host";
            o.core.private_coop = o.front_menu = true;
        }
#endif
        else if (a == "--powerups" && has1) o.core.powerups = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 0));
        else if (a == "--trace" && has1) o.trace_path = argv[++i];
        else if (a == "--hash-parts" && has1) o.hash_parts_path = argv[++i];
        else if (a == "--sync-calls" && has1) o.sync_calls_path = argv[++i];
        else if (a == "--combo-reset" && has1) o.core.force_combo_reset_frame = std::atol(argv[++i]);
        else if (a == "--trace-visible") o.trace_visible = true;
        else if (a == "--trace-game") o.trace_game = true;
        else if (a == "--compare-trace" && has1) o.compare_trace_path = argv[++i];
        else if (a == "--report" && has1) o.report_path = argv[++i];
        else if (a == "--gameplay-blocks" && has1) o.gameplay_blocks_path = argv[++i];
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
        else if (a == "--shot-wide" && has2) {
            o.shots_wide.push_back({std::atol(argv[i + 1]), argv[i + 2]});
            i += 2;
        }
        else if (a == "--picture-rect" && has1) o.picture_rect = argv[++i];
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
        } else if (a == "--load-at" && has2) {
            o.load_at = std::atol(argv[i + 1]);
            o.load_path = argv[i + 2];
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
#ifdef WWF_FRONT_MENU
    // The launcher passes --img img, so the art place is the generated directory, not a copy of the
    // default images path.
    if (o.core.free_play) o.core.art_dir = o.core.gen_dir;
    o.core.training_mode = o.core.free_play && !o.no_training;
    o.core.hide_select_free_play = o.core.free_play;
    if (o.headless_frames < 0 && o.core.free_play && !o.dev && o.start_path.empty()) o.front_menu = true;
#endif
    return true;
}

bool save_bmp(const std::string &path, const uint32_t *argb, int width = wwf::kScreenW, int height = wwf::kScreenH)
{
    // Headless captures use the same framebuffer as the window, without initializing a video backend.
    const uint32_t data_size = static_cast<uint32_t>(width) * static_cast<uint32_t>(height) * 4;
    const uint32_t header_size = 14 + 108; // file header and BITMAPV4HEADER
    std::ofstream out(path, std::ios::binary);
    auto little = [&](uint32_t value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) out.put(static_cast<char>(value >> (i * 8)));
    };
    out.write("BM", 2);
    little(header_size + data_size, 4);
    little(0, 4);
    little(header_size, 4);
    little(108, 4);
    little(static_cast<uint32_t>(width), 4);
    little(static_cast<uint32_t>(height), 4);
    little(1, 2);
    little(32, 2);
    little(3, 4); // BI_BITFIELDS, with the same ARGB masks as the SDL surface
    little(data_size, 4);
    for (int i = 0; i < 4; ++i) little(0, 4);
    for (uint32_t field : {0x00ff0000u, 0x0000ff00u, 0x000000ffu, 0xff000000u, 0x57696e20u}) little(field, 4);
    for (int i = 0; i < 12; ++i) little(0, 4);
    std::vector<char> row(static_cast<size_t>(width) * 4);
    for (int y = height - 1; y >= 0; --y) {
        for (int x = 0; x < width; ++x) {
            uint32_t pixel = argb[static_cast<size_t>(y) * width + x];
            for (int c = 0; c < 4; ++c) row[x * 4 + c] = static_cast<char>(pixel >> (8 * c));
        }
        out.write(row.data(), row.size());
    }
    out.close();
    return out.good();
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
    wwf::audio::Player player, menu_player;
    int rate = 48000;
    double carry = 0;
    std::vector<int16_t> buf, menu_buf;
    std::string error;
    long frames = 0;
    bool open(const Options &o)
    {
        if (o.sound_dir.empty()) return false;
        std::string err;
        if (!player.open(o.sound_dir, rate, err) || (o.front_menu && !menu_player.is_open() && !menu_player.open(o.sound_dir, rate, err))) {
            std::fprintf(stderr, "no sound: %s\n", err.c_str());
            return false;
        }
        return true;
    }
    void bytes(const std::vector<int> &v)
    {
        for (int b : v) {
            player.byte(b);
        }
    }
    const std::vector<int16_t> &frame(wwf::Core &core, wwf::FrontMenu &menu, bool output, uint64_t previous_board_frame,
                                      const std::vector<int> &transition_sounds = {})
    {
        auto game_bytes = core.take_sound_bytes();
        auto cues = menu.take_sound_commands();
        if (!output) return buf;
        const auto &levels = menu.audio_levels();
        player.set_volume(levels[0] / 10.0f);
        player.set_mix(levels[1] / 10.0f, levels[2] / 10.0f);
        menu_player.set_mix(levels[1] / 10.0f, levels[2] / 10.0f);
        bytes(game_bytes);
        for (int cue : cues) menu_player.command(cue);
        for (int cue : transition_sounds) menu_player.command(cue);
        carry += rate / wwf::kArcadeHz;
        const int n = static_cast<int>(carry);
        carry -= n;
        buf.resize(static_cast<size_t>(n) * 2);
        // Rendering also advances the DCS reset handshake and voice clocks. The menu
        // has its own player and keeps running while the arcade board is paused.
        if (core.frame_count() != previous_board_frame) player.render(buf.data(), n);
        else std::fill(buf.begin(), buf.end(), 0);
        menu_player.set_volume(player.volume());
        if (menu.visible()) {
            menu_player.render(buf.data(), n);
        } else if (menu_player.has_active_voice()) {
            // The music stops at Play, but let the pick finish over the first game frames.
            menu_buf.resize(buf.size());
            menu_player.render(menu_buf.data(), n);
            for (size_t i = 0; i < buf.size(); ++i)
                buf[i] = static_cast<int16_t>(std::clamp(int(buf[i]) + menu_buf[i], -32768, 32767));
        }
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

int run_headless(const Options &o, wwf::Core &core, wwf::FrontMenu &menu)
{
#ifdef WWF_FRONT_MENU
    std::unique_ptr<wwf::CoopLink> link;
    if (o.core.private_coop) {
        if (o.coop_test_role.empty()) return 2;
        const auto signature = wwf::coop_signature(o.executable.c_str(), core.state_hash());
        if (!signature) return 1;
        const bool lan_host = o.coop_test_role == "lan-host";
        link = std::make_unique<wwf::CoopLink>(signature, lan_host ? "" : wwf::coop_relay_endpoint(o.executable.c_str()), o.executable);
        if (o.coop_test_role == "host" || lan_host) {
            link->host();
        } else if (o.coop_test_role == "partner") link->play_with_partner();
        else link->join(o.coop_test_role);
        bool announced = false;
        const auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(30);
        while (link->state() != wwf::CoopLink::State::playing) {
            link->poll();
            if (link->pairing() && !announced && link->state() == wwf::CoopLink::State::waiting) {
                std::puts("waiting for partner"); std::fflush(stdout); announced = true;
            }
            if (link->hosting() && !announced && !link->invite().empty()) {
                std::printf("invite %s\n", link->invite().c_str()); std::fflush(stdout);
                announced = true;
            }
            if (link->hosting() && link->state() == wwf::CoopLink::State::ready) link->start();
            if (link->state() == wwf::CoopLink::State::ended || std::chrono::steady_clock::now() > deadline) {
                std::fprintf(stderr, "Lobby: %s (last stage: %s)\n", link->message().c_str(),
                             link->last_stage().c_str()); return 1;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        menu.start_coop();
    }
#endif
    FrameAudio audio;
    const bool sound = !o.audio_out.empty() && audio.open(o);
    std::vector<int16_t> pcm;
    FILE *slog = o.sound_log.empty() ? nullptr : std::fopen(o.sound_log.c_str(), "w");
    if (!o.original_blocks_path.empty()) core.enable_original_block_profile();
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
            if (fr != static_cast<long>(ref_hashes.size())) break;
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
    if (!o.start_path.empty()) menu.loaded_game();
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
#ifdef WWF_FRONT_MENU
        if (link) {
            const auto local = in.player[0];
            while (!link->input(local, link->needs_hash() ? core.state_hash() : 0, in)) {
                if (link->state() == wwf::CoopLink::State::ended) {
                    std::fprintf(stderr, "Co-op frame %ld: %s\n", f, link->message().c_str()); return 1;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
#endif
        const auto previous_board_frame = core.frame_count();
        if (!menu.step(in)) {
            std::fprintf(stderr, "%s\n", menu.error().c_str());
            if (trace) std::fclose(trace);
            return 1;
        }
        // --load-at FRAME FILE: the quick-load key's path (F8) at that frame, after the frame it interrupts: the
        // pictures captured here are the restored scene's before the next frame draws. Test aid.
        if (f == o.load_at) {
            const bool loaded = core.load_state(o.load_path);
            if (loaded) menu.loaded_game();
            std::printf("load-at %ld: %s\n", f, loaded ? "ok" : "failed");
            if (!loaded) return 1;
        }
        if (slog) {
            const std::vector<int> cmds = core.take_sound_bytes();
            for (int v : cmds) std::fprintf(slog, "%ld %d\n", f, v);
            audio.bytes(cmds);
        }
        const auto &b = audio.frame(core, menu, sound, previous_board_frame);
        if (sound) {
            if (!o.audio_out.empty()) pcm.insert(pcm.end(), b.begin(), b.end());
            if (!audio.error.empty()) {
                std::fprintf(stderr, "%s\n", audio.error.c_str());
                return 1;
            }
        }
        if (trace)
            std::fprintf(trace, "%ld %016llx\n", f,
                         static_cast<unsigned long long>(o.trace_game      ? core.game_hash()
                                                         : o.trace_visible ? core.visible_hash()
                                                                           : core.state_hash()));
        if (!o.compare_trace_path.empty()) {
            const unsigned long long h =
                o.trace_game ? core.game_hash() : o.trace_visible ? core.visible_hash() : core.state_hash();
            if (static_cast<size_t>(f) >= ref_hashes.size() || ref_hashes[static_cast<size_t>(f)] != h) {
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
            if (s.frame == f && !save_bmp(s.path, menu.picture()))
                std::fprintf(stderr, "cannot write %s\n", s.path.c_str());
        for (const Options::Shot &s : o.shots_wide) {
            if (s.frame != f) continue;
            const uint32_t *wide = menu.picture_wide();  // the arena's wide frame, or the menu's wide composition
            if (!wide || !save_bmp(s.path, wide, wwf::video::kWideW, wwf::video::kWideH))
                std::fprintf(stderr, "cannot write wide picture %s\n", s.path.c_str());
        }
    }
    if (trace) std::fclose(trace);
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
    if (!o.original_blocks_path.empty() && !core.write_original_block_profile(o.original_blocks_path)) {
        std::fprintf(stderr, "cannot write original block profile %s\n", o.original_blocks_path.c_str());
        return 2;
    }
    if (!o.profile_path.empty() && !core.write_dispatch_profile(o.profile_path))
        std::fprintf(stderr, "cannot write %s\n", o.profile_path.c_str());
#ifdef WWF_FRONT_MENU
    if (link) link->finish();
#endif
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
    if (!o.report_path.empty()) {
        FILE *rf = std::fopen(o.report_path.c_str(), "w");
        if (!rf) {
            std::fprintf(stderr, "cannot write %s\n", o.report_path.c_str());
            return 1;
        }
        std::fputs(report.c_str(), rf);
        std::fclose(rf);
    }
    if (o.expect_gamestate != -9999 && core.game_state() != o.expect_gamestate) {
        std::fprintf(stderr, "expected GAMSTATE %d\n", o.expect_gamestate);
        return 1;
    }
    return 0;
}

// The window, menu music and output queue survive a change between local and
// network sessions. Each fresh board still gets its own DCS player and clock.
struct WindowSession {
    wwf::Renderer renderer;
    wwf::Gamepads pads;  // the players' gamepads, kept across sessions (hot-plugged)
    FrameAudio audio;
    SDL_AudioDeviceID device = 0;
    Uint32 preroll = 0;
    bool keep_menu_music = false;

    ~WindowSession() { if (device) SDL_CloseAudioDevice(device); }

    void prepare_audio(const Options &o)
    {
        if (device) {
            audio.player = wwf::audio::Player{};
            audio.carry = 0;
        }
        if (!audio.open(o) || device) return;
        SDL_AudioSpec want{}, have{};
        want.freq = audio.rate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        device = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (device) preroll = 2u * have.samples * have.channels * sizeof(int16_t);
        else std::fprintf(stderr, "no sound device: %s\n", SDL_GetError());
    }

    void pump_menu_audio(wwf::FrontMenu &menu)
    {
        auto commands = menu.take_sound_commands();
        auto doors = renderer.take_transition_sounds();
        if (!device) return;
        for (int command : commands) audio.menu_player.command(command);
        for (int command : doors) audio.menu_player.command(command);
        const auto &mix = menu.audio_levels();
        audio.menu_player.set_volume(mix[0] / 10.0f);
        audio.menu_player.set_mix(mix[1] / 10.0f, mix[2] / 10.0f);
        std::array<int16_t, 1024> pcm;
        while (SDL_GetQueuedAudioSize(device) < preroll) {
            audio.menu_player.render(pcm.data(), static_cast<int>(pcm.size() / 2));
            if (SDL_QueueAudio(device, pcm.data(), sizeof(pcm)) != 0) break;
        }
    }
};

int run_window(const Options &o, wwf::Core &core, wwf::FrontMenu &menu, WindowSession &window)
{
    auto &ren = window.renderer;
    std::string err;
    if (!ren.is_open() && !ren.open("WWF WrestleMania - engine", wwf::kScreenW, wwf::kScreenH, 1280, 960, err, "display.txt",
             o.safe_video)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::printf("renderer: %s, logic %.4f Hz\n", ren.renderer_name(), wwf::kArcadeHz);
    menu.set_display(&ren);  // the settings' Display page changes the window's picture
    menu.set_pads(&window.pads);
    // --dev / --start-state: the game runs directly (no front menu) and the snapshot is loaded here.
    if (!o.start_path.empty() && !core.load_state(o.start_path)) {
        std::fprintf(stderr, "cannot load state %s\n", o.start_path.c_str());
        return 1;
    }
    const bool online = o.core.private_coop;
    window.prepare_audio(o);
    auto &audio = window.audio;
    const auto dev = window.device;
    if (window.keep_menu_music) menu.take_sound_commands(); // enter_main queued an already playing theme
    window.keep_menu_music = false;
    auto pump_audio = [&] { window.pump_menu_audio(menu); };
    if (dev) SDL_PauseAudioDevice(dev, 0);
    wwf::CoopLog *log = nullptr;
#ifdef WWF_FRONT_MENU
    std::unique_ptr<wwf::CoopLink> link;
    if (online) {
        const auto signature = wwf::coop_signature(o.executable.c_str(), core.state_hash());
        if (!signature) return 1;
        link = std::make_unique<wwf::CoopLink>(signature, wwf::coop_relay_endpoint(o.executable.c_str()), o.executable);
        const auto choice = wwf::enter_lobby(*link, menu, ren, pump_audio);
        if (choice != wwf::LobbyResult::play) {
            window.keep_menu_music = choice == wwf::LobbyResult::back;
            return window.keep_menu_music ? open_local : 0;
        }
        log = link->log();
        menu.start_coop();
    }
#endif
    const Uint32 audio_preroll = online ? window.preroll : 0;
    bool audio_playing = !online;
    if (dev) SDL_PauseAudioDevice(dev, online ? 1 : 0);
    // at most this much sound waits in the device's queue (more - fast forward, a stall - is dropped)
    const Uint32 max_queued = static_cast<Uint32>(audio.rate * 4 * 15 / 100);

    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    const double step_s = 1.0 / wwf::kArcadeHz;
    if (log) log->event(0, "devices", "renderer=%s audio_hz=%d preroll_bytes=%u target_fps=%.2f",
                        ren.renderer_name(), dev ? audio.rate : 0, audio_preroll, wwf::kArcadeHz);
    Uint64 last = SDL_GetPerformanceCounter();
    const Uint64 start = last;
    double acc = 0, step_time = 0;
    long steps = 0, shown = 0;
    bool paused = false, step_once = false, dev_pause_done = false;  // --dev
    long dev_steps_left = o.dev_steps;
    bool running = true, pause_pressed = false;
    uint16_t held_during_change[2]{};
    const auto dev_status = [&]() {
        // The developer status line: frame, both inputs, health by the fighters' PLYRNUM, mode and animation.
        wwf::ArcadeInput cur = wwf::read_keyboard(menu.bindings());
        const auto life = core.symbol("life_data");
        const auto table = core.symbol("process_ptrs");
        uint32_t fighter[2] = {};
        unsigned fighter_num[2] = {0, 1};
        for (unsigned pid = 0, found = 0; pid < 16 && found < 2; ++pid) {
            const auto base = core.peek32(table + pid * 0x20);
            if (!base || base < 0x01000000u || base >= 0x01100000u) continue;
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
    int next_session = 0;
    std::vector<uint32_t> wide_fallback;
    const auto window_picture = [&]() -> wwf::FramePixels {
        if (ren.frame_view() == wwf::FrameView::Wide) {
            if (const auto *wide = menu.picture_wide()) return {wide, wwf::video::kWideW, wwf::kScreenH};
            // A newly loaded snapshot has only the board's framebuffer until its next render.
            wide_fallback.resize(wwf::video::kWideW * wwf::kScreenH);
            wwf::video::widen_classic_picture(menu.picture(), wide_fallback.data());
            return {wide_fallback.data(), wwf::video::kWideW, wwf::kScreenH};
        }
        return {menu.picture(), wwf::kScreenW, wwf::kScreenH};
    };
    while (running) {
        ren.poll_display_trial();  // a trial reverts after 15 s of real time, also when paused or unfocused
        if (!ren.display_pending()) menu.display_trial_finished();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_RENDER_DEVICE_RESET || e.type == SDL_RENDER_TARGETS_RESET)
                ren.reset_video_textures();
            if (e.type == SDL_QUIT) {
                if (log) log->finish(steps, "window closed");
                running = false;
            }
            window.pads.handle(e);  // a gamepad connected or gone
            if (ren.changing_screen()) continue;
            // The Controls page waiting for a pad button: the pad's press binds (its Back cancels).
            if (wwf::Gamepads::is_pause(e) && menu.cancel_capture()) continue;
            if (const int pressed = wwf::Gamepads::bindable(e); pressed != wwf::kPadNone && menu.capture_pad(pressed))
                continue;
            // The pad's Back / View / Select: pause, or back out of the settings (as Esc; it never quits the game).
            if (wwf::Gamepads::is_pause(e) && !online && !menu.transitioning()) {
                if (menu.display_confirmation_pending()) menu.back();
                else if (menu.paused() || menu.can_pause()) pause_pressed = true;
                else if (menu.settings()) menu.back();
            }
            if (((!online && menu.visible()) || menu.display_confirmation_pending()) &&
                (e.type == SDL_MOUSEMOTION || (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT))) {
                const bool click = e.type == SDL_MOUSEBUTTONDOWN;
                int gx = 0, gy = 0;  // the window position in game pixels (the picture is letterboxed and scaled)
                if (ren.to_game(click ? e.button.x : e.motion.x, click ? e.button.y : e.motion.y, gx, gy)) {
                    // The menu's boxes are laid out on the classic canvas, which sits at kWideLeft in the wide picture.
                    if (ren.presented_wide()) gx -= wwf::video::kWideLeft;
                    if (click) menu.click(gx, gy);
                    else menu.hover(gx, gy);
                }
            }
            if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                if (menu.capture_key(e.key.keysym.scancode)) continue;
                switch (e.key.keysym.sym) {
                case SDLK_ESCAPE:
                    if (menu.transitioning()) break;
                    if (menu.display_confirmation_pending()) { menu.back(); break; }  // Escape reverts the trial
                    if (online) {
                        if (log) log->finish(steps, "local exit");
                        next_session = open_local;
                        running = false;
                    }
                    else if (menu.paused() || menu.can_pause()) pause_pressed = true;
                    else if (menu.settings()) menu.back();
                    else running = false;
                    break;
                case SDLK_F6:
                    if (o.dev) {
                        if (paused) step_once = true;  // one frame per press, only while paused
                    } else if (log) {
                        log->event(steps, "player_marker");
                    }
                    break;
                case SDLK_SPACE:
                    if (o.dev) paused = !paused;
                    break;
                case SDLK_F11: {
                    // The same shared confirmation dialog as the Display page's Apply: Keep Changes / Revert with the
                    // 15 s real-time revert, over whatever is on screen (a menu page or the match).
                    if (ren.display_pending()) {
                        ren.keep_display();
                        menu.display_trial_finished();
                    } else {
                        std::string error;
                        if (ren.try_toggle_fullscreen(error))
                            menu.display_trial_started(ren.display_deadline(), !online);
                        else if (!error.empty()) std::fprintf(stderr, "Display change rejected: %s\n", error.c_str());
                    }
                    menu.display_changed();
                    break;
                }
                case SDLK_MINUS:
                case SDLK_EQUALS:
                    menu.change_master(e.key.keysym.sym == SDLK_MINUS ? -1 : 1);
                    std::printf("volume %d%%\n", menu.audio_levels()[0] * 10);
                    break;
                case SDLK_F9: if (!menu.display_editing()) ren.toggle_aspect(); break;
                case SDLK_F10: if (!menu.display_editing()) ren.cycle_filter(); break;
                case SDLK_F5: if (!menu.display_editing()) ren.toggle_scanlines(); break;
                case SDLK_F12:
                    if (!menu.display_editing())
                        ren.set_frame_view(ren.frame_view() == wwf::FrameView::Wide ? wwf::FrameView::Classic
                                                                                    : wwf::FrameView::Wide);
                    menu.display_changed();
                    break;
                case SDLK_F7: if (!online) std::printf("quick save: %s\n", core.save_state("quick.state") ? "ok" : "failed"); break;
                case SDLK_F8: {
                    if (online || menu.transitioning()) break;
                    bool loaded = core.load_state("quick.state");
                    if (loaded) menu.loaded_game();
                    std::printf("quick load: %s\n", loaded ? "ok" : "failed");
                    break;
                }
                default: break;
                }
            }
        }
        if (o.dev && o.dev_test) {
            const auto push_key = [](SDL_Keycode key, bool repeat) {
                SDL_Event ev{};
                ev.type = SDL_KEYDOWN;
                ev.key.keysym.sym = key;
                ev.key.repeat = repeat ? 1 : 0;
                SDL_PushEvent(&ev);
            };
            if (shown == 40) { push_key(SDLK_SPACE, false); std::printf("dev-test: Space -> pause\n"); }
            else if (shown == 70) { push_key(SDLK_F6, false); std::printf("dev-test: F6 press -> one frame\n"); }
            else if (shown == 100) {
                for (int k = 0; k < 8; ++k) push_key(SDLK_F6, true);
                std::printf("dev-test: F6 held (8 auto-repeats)\n");
            }
            else if (shown == 160) { push_key(SDLK_F6, false); std::printf("dev-test: F6 press -> one frame\n"); }
            else if (shown == 200) { push_key(SDLK_SPACE, false); std::printf("dev-test: Space -> resume\n"); }
            else if (shown == 240) { std::printf("dev-test: done\n"); }
        }
        const Uint64 now = SDL_GetPerformanceCounter();
        double dt = static_cast<double>(now - last) / freq;
        if (log) log->duration(steps, wwf::CoopLog::loop, dt * 1000);
        last = now;
        if (dt > 0.25) dt = 0.25;  // after a stall (window drag, breakpoint): do not try to catch up
        if (!running) break;
        const bool fast = !online && SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_TAB] != 0;
        acc += fast ? dt * 4 : dt;
        // Keep time owed during short network stalls so the simulation and audio can catch up together.
        if (online) acc = std::min(acc, 4 * step_s);
        int n = 0;
        bool waiting_for_input = false;
        if (o.dev && !dev_pause_done && o.dev_pause_at >= 0 &&
            static_cast<long>(core.frame_count()) >= o.dev_pause_at) {
            dev_pause_done = true;
            paused = true;
            std::printf("dev: paused at frame %ld\n", static_cast<long>(core.frame_count()));
        }
        if (o.dev && paused) {
            acc = 0;
            if (dev_steps_left > 0) step_once = true;
        }
        while ((acc >= step_s || (o.dev && step_once)) && n < 8) {
            wwf::ArcadeInput in = wwf::read_keyboard(menu.bindings());
            window.pads.sample(menu.bindings(), in);  // the gamepads add their buttons
            for (int p = 0; p < 2; ++p) {
                if (ren.changing_screen()) held_during_change[p] = in.player[p];
                held_during_change[p] &= in.player[p];
                in.player[p] &= ~held_during_change[p];
            }
            if (pause_pressed) { in.player[0] |= wwf::BTN_PAUSE; pause_pressed = false; }
            o.script.apply(o.front_menu ? steps : static_cast<long>(core.frame_count()), in);
#ifdef WWF_FRONT_MENU
            uint64_t hash = 0;
            if (link && link->needs_hash()) {
                const Uint64 hash_start = SDL_GetPerformanceCounter();
                hash = core.state_hash();
                log->duration(steps, wwf::CoopLog::hash, (SDL_GetPerformanceCounter()-hash_start)*1000.0/freq);
            }
            if (link && !link->input(in.player[0], hash, in)) {
                if (link->state() == wwf::CoopLink::State::ended) {
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Private Co-op", link->message().c_str(), nullptr);
                    next_session = open_local; running = false;
                }
                waiting_for_input = true;
                break;
            }
#endif
            const Uint64 t0 = SDL_GetPerformanceCounter();
            const auto previous_board_frame = core.frame_count();
            const bool was_paused = menu.paused();
            wwf::FramePixels difficulty_page{};
            if (online && menu.at_coop_difficulty()) difficulty_page = window_picture();
            if (!menu.step(in)) {
                if (log) log->finish(steps, menu.error().c_str());
                std::fprintf(stderr, "%s\n", menu.error().c_str());
                return 1;
            }
            if (online && !difficulty_page.data && menu.at_coop_difficulty()) {
                // SELECT.ASM already closed the native doors before INPREGAME.
                ren.reveal_from_stone(menu.door_art());
            } else if (difficulty_page.data && !menu.at_coop_difficulty()) {
                ren.start_screen_change(difficulty_page, menu.door_art());
            }
            const Uint64 sim_end = SDL_GetPerformanceCounter();
            const double logic_seconds = static_cast<double>(sim_end - t0) / freq;
            if (log) log->duration(steps, wwf::CoopLog::logic, logic_seconds * 1000);
            step_time += logic_seconds;
            const auto &b = audio.frame(core, menu, dev != 0, previous_board_frame, ren.take_transition_sounds());
            if (dev) {
                if (!was_paused && menu.paused()) SDL_ClearQueuedAudio(dev);
                const Uint32 queued = SDL_GetQueuedAudioSize(dev);
                if (log) log->audio(steps, queued * 1000.0 / (audio.rate * 4), audio_playing && !queued);
                if (online && audio_playing && !queued) {
                    SDL_PauseAudioDevice(dev, 1);
                    audio_playing = false;
                }
                if (queued < max_queued) {
                    const auto bytes = static_cast<Uint32>(b.size() * sizeof b[0]);
                    if (SDL_QueueAudio(dev, b.data(), bytes) == 0 && !audio_playing && queued + bytes >= audio_preroll) {
                        SDL_PauseAudioDevice(dev, 0);
                        audio_playing = true;
                    }
                }
            }
            if (log) log->duration(steps, wwf::CoopLog::mix, (SDL_GetPerformanceCounter()-sim_end)*1000.0/freq);
            acc -= step_s;
            n++;
            steps++;
            if (o.dev && paused) {
                const bool forced = step_once;
                step_once = false;
                if (forced) std::printf("dev: %s\n", dev_status().c_str());
                if (forced && dev_steps_left > 0 && --dev_steps_left > 0) step_once = true;
                acc = 0;
                break;  // one frame per press, then frozen again
            }
            // Present every step of the menu's door animation, even when the loop is catching up.
            if (menu.transitioning()) break;
            if (menu.wants_coop() || (online && menu.at_main())) {
                next_session = online ? open_local : open_coop;
                running = false;
                break;
            }
            if (menu.wants_quit()) {  // QUIT confirmed in the main menu
                if (log) log->finish(steps, "quit");
                running = false;
                break;
            }
        }
        if (n == 8) acc = 0;
        if (waiting_for_input && n == 0 && !ren.changing_screen()) { SDL_Delay(1); continue; }
        const Uint64 render_start = log ? SDL_GetPerformanceCounter() : 0;
        const auto frame = window_picture();
        ren.present(frame.data, frame.width, frame.height, !menu.preparing_selection());
        if (log) log->duration(steps ? steps-1 : 0, wwf::CoopLog::present, (SDL_GetPerformanceCounter()-render_start)*1000.0/freq);
        shown++;
        if (o.dev) SDL_SetWindowTitle(ren.window(), dev_status().c_str());    }
    const double wall = static_cast<double>(SDL_GetPerformanceCounter() - start) / freq;
    std::printf("ran %.1f s: %ld game frames (%.2f per second, arcade %.2f), %ld shown, game logic %.3f ms per frame\n",
                wall, steps, steps / wall, wwf::kArcadeHz, shown, steps ? step_time * 1000.0 / steps : 0.0);
    std::printf("%s", core.native_report().c_str());
    if (dev) audio.report();
    if (next_session) {
#ifdef WWF_FRONT_MENU
        link.reset();
#endif
        if (dev) SDL_PauseAudioDevice(dev, 0);
        if (!ren.cover_for_handoff(window_picture(), menu.door_art(), pump_audio)) return 0;
        window.keep_menu_music = next_session == open_coop;
    }
    return next_session;
}

int run_session(Options o, WindowSession &window)
{
    const std::string preferences = o.core.cmos_path;
    if (o.core.private_coop) {
        o.core.cmos_path.clear();
        o.core.natives = o.core.free_play = o.core.skip_selftest = o.core.unlimited_select = true;
        o.core.powerups = o.core.dip_on = 0;
        o.core.training_mode = false;
    }
    wwf::Core core;
    std::string err;
    if (!core.init(o.core, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    wwf::FrontMenu menu(core);
    if (o.front_menu && !menu.open(o.core.gen_dir, preferences)) {
        std::fprintf(stderr, "%s\n", menu.error().c_str());
        return 1;
    }
    return o.headless_frames >= 0 ? run_headless(o, core, menu) : run_window(o, core, menu, window);
}
}  // namespace

int main(int argc, char **argv)
{
    Options o;
    if (!parse_args(argc, argv, o)) return 2;
    // The picture's place in an output: the same geometry the window uses (picture_layout.h), without a window, so
    // the framing can be checked at any resolution (--picture-rect 1280x720).
    if (!o.picture_rect.empty()) {
        int w = 0, h = 0;
        if (std::sscanf(o.picture_rect.c_str(), "%dx%d", &w, &h) != 2) {
            std::fprintf(stderr, "--picture-rect: WxH, e.g. 1920x1080\n");
            return 2;
        }
        for (const bool square : {false, true}) {
            for (const bool whole : {false, true}) {
                const auto classic = wwf::picture_placement(w, h, wwf::kScreenW, wwf::kScreenH, wwf::kScreenW,
                                                            wwf::kScreenH, square, whole);
                const auto wide = wwf::picture_placement(w, h, wwf::video::kWideW, wwf::video::kWideH, wwf::kScreenW,
                                                         wwf::kScreenH, square, whole);
                std::printf("picture %dx%d square=%d pixel=%d classic=%d,%d,%dx%d wide=%d,%d,%dx%d\n", w, h,
                            square ? 1 : 0, whole ? 1 : 0, classic.x, classic.y, classic.width, classic.height,
                            wide.x, wide.y, wide.width, wide.height);
            }
        }
        return 0;
    }
#ifdef SDL_MAIN_HANDLED
    if (o.headless_frames < 0) SDL_SetMainReady();
#endif
    // Pads by button position (bottom, right, left, top), whatever their labels: one default layout for all.
    // (With a window only: headless runs never load SDL, it is delay-loaded and may not be there.)
    if (o.headless_frames < 0) SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
    if (o.headless_frames < 0 &&
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    int rc;
    {
        WindowSession window;
        do {
            rc = run_session(o, window);
            o.core.private_coop = rc == open_coop;
        } while (rc == open_local || rc == open_coop);
    }
    if (o.headless_frames < 0) SDL_Quit();
    return rc;
}

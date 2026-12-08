// The game core: the original program (translated by tools/xlat) on the engine's machine (src/machine), with the
// native replacements of its routines (src/native). The rest of the engine talks to the game only through this
// interface (src/core_machine.cpp).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "input.h"
#include "audio/event.h"

namespace wwf {

// Original arcade timing (MAME midwunit: 8 MHz pixel clock / (506 x 289)). Game logic runs at exactly this rate.
constexpr double kArcadeHz = 8000000.0 / (506.0 * 289.0);  // 54.7068397...
constexpr int kScreenW = 400;
constexpr int kScreenH = 254;

struct CoreConfig {
    std::string gen_dir;    // generated tables (tools/xlat/ximg.py: imgrom.txt)
    std::string img_dir;    // orig/IMG
    std::string art_dir;    // experimental indexed image replacements (front menu, portraits, HUD)
    std::string prog_dir;   // the translator's program image and symbols (rom.bin, symbols.txt: the engine's machine)
    std::string cmos_path;  // operator settings / high scores, saved on shutdown ("" = not saved)
    // Free-play cold start prepares settings, display, processes and sound directly before the game loop.
    // Both off = the arcade board's own power-on (--arcade-boot: what the reference scenarios are timed against).
    bool skip_selftest = true;
    bool free_play = true;
    bool training_mode = false;       // TRAINING: a random idle opponent, unlimited health/combo/time
    bool private_coop = false;        // the invite-only co-op lobby
    bool hide_select_free_play = false;  // the experimental wrestler grid without the free play labels
    bool unlimited_select = false;    // wait for manual confirmation of wrestler and match mode
    long force_combo_reset_frame = -1;  // test aid: run the combo display reset at this frame
    unsigned powerups = 0;  // the game's secret options (GAME.EQU): 1 no blocking, 2 instant combos, 128 buddy mode...
    bool natives = true;    // run the native replacements of original routines (src/native)
    // DIP switches turned on, as the game numbers them after READ_DIP (DIP.EQU ..._B, e.g. 4 = DPTDON: time and
    // date in the attract mode). The board reads them active low with the bits of each byte reversed.
    uint16_t dip_on = 0;
    // Test aid: every blit is drawn by both the engine's blitter (src/video) and the core's own, and the pixels they
    // write must be the same (the first difference stops the run).
    bool video_crosscheck = false;
    // The frame ends at the display interrupt's line even when the game is not done (the old timing model: the
    // game's course then depends on the instructions per frame). Default: the frame waits for the game.
    bool fixed_frame = false;
};

class Core {
public:
    Core();
    ~Core();
    Core(const Core &) = delete;
    Core &operator=(const Core &) = delete;

    bool init(const CoreConfig &cfg, std::string &error);
    // A fresh game with the same configuration (the front menu's Play and Back): the settings stay.
    bool restart();
    bool in_training() const;
    // Advances the game by one arcade frame with this input. Returns false on a core fault (message in error()).
    bool step(const ArcadeInput &in);
    // The shown picture, kScreenW x kScreenH pixels, 0xAARRGGBB.
    const uint32_t *frame_argb();
    // The wide picture (video/screen.h: kWideW x kWideH): the shown page drawn from the game's descriptions before
    // the classic clip, the classic picture centered in it. Nullptr when the shown page has no display list (screens
    // the game does not draw that way).
    const uint32_t *frame_argb_wide();

    uint64_t frame_count() const;
    uint64_t blit_count() const;  // blits the engine's blitter drew
    uint64_t frame_dispatches() const;  // entries into the virtual CPU dispatcher during frame execution
    bool used_virtual_cpu() const;  // any frame dispatch, synchronous dispatch/call or trap since startup
    // The bytes the game wrote to the sound board since the last call, in order; -1 / -2: its reset line asserted /
    // released.
    std::vector<int> take_sound_bytes();
    std::vector<audio::SoundEvent> take_sound_events();
    // How often each kind of blit came (scaled, flipped, each write mode, clipped...): "name count" lines. Shows which
    // of the blitter's rules a session exercised (with the crosscheck: checked against the core's blitter).
    std::string blit_features() const;
    int game_state() const;  // GAMSTATE (-1 if unknown): 1 attract, 2 select, 4 in a match, ...
    // Test aid: instructions the CPU gets per frame (the core's own default is 110000). Fewer make the game cut
    // routines off mid-way at frame ends much more often (slow motion), which exercises native code handing over.
    void set_frame_insns(int32_t n);
    // Test aid: counts every dispatch (calls, returns, indirect jumps) by target address; write_dispatch_profile
    // lists them with their symbols, most frequent first.
    void enable_dispatch_profile();
    // Count translated blocks that actually ran, including synchronous calls from the native port.
    void enable_original_block_profile();
    // Profiles from power-on: each block records screens (1), selection (2) and/or match (4).
    bool enable_gameplay_block_profile();
    bool write_gameplay_block_profile(const std::string &path) const;
    bool write_original_block_profile(const std::string &path) const;
    void enable_sync_call_profile();
    bool write_sync_call_profile(const std::string &path) const;
    bool write_dispatch_profile(const std::string &path) const;
    // With the dispatch profile on: the instructions the original (not native code) ran since the last call, and the
    // dispatch target (a label) that ran most of them. Counted per dispatch, so a frame boundary inside a dispatch
    // goes to the frame the dispatch ends in.
    struct FrameOriginal {
        uint64_t total = 0, top = 0;
        std::string top_name;
        std::string all;  // every label the original ran this frame: "name=n;name=n" (by label, most first)
    };
    FrameOriginal take_frame_original();
    bool save_state(const std::string &path);
    bool load_state(const std::string &path);
    const std::string &error() const { return error_; }
    std::string native_report() const;
    uint32_t symbol(const char *name) const;     // a label's address (0 if unknown)
    void poke32(uint32_t addr, uint32_t value);  // write game memory (test aid: --poke)
    uint32_t peek32(uint32_t addr) const;        // read game memory (test aid: --watch)  // per replaced routine: native runs / original runs
    // Hash of the machine as the game sees it: work RAM, CMOS, CPU registers/flags/PC, color RAM and the picture.
    // Compared frame by frame between runs, it finds the first frame where two runs differ.
    uint64_t state_hash() const;
    // Only what the machine shows and plays (screen, palette, sound board bytes, CMOS): the same for two layouts of
    // the program (--trace-visible), where state_hash is not (return addresses in RAM, the pc).
    uint64_t visible_hash() const;
    // The game's state only (--trace-game): RAM without the processes' stacks and stack pointers, the DMA queue and
    // the debug load meter, plus what visible_hash covers. Native code that does what the original does in another
    // way keeps this, not state_hash, the same.
    uint64_t game_hash() const;
    // The pieces game_hash is built from (--hash-parts): which of them two runs differ in first.
    struct GameHashParts {
        uint64_t ram, cmos, screen_row, sound, colram, fb;
    };
    GameHashParts game_hash_parts() const;

    struct Impl;  // the core behind it (core_machine.cpp)

private:
    CoreConfig config_;
    std::unique_ptr<Impl> impl_;
    std::string error_;
};

}  // namespace wwf

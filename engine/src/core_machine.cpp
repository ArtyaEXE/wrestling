// The Core (core.h) on the engine's own machine (src/machine) and the game code our translator generates
// (tools/xlat, docs/TRANSLATOR.md). Its checks (--video-crosscheck): the input words against the board's registers,
// the shown page against the display start register.
#include "core.h"
#include "game/training.h"
#include "game/private_coop.h"
#include "game/select_navigation.h"
#include "cmos_settings.h"
#include "xlat/eq.h"
#include "game/announcer_queue.h"
#include "game/boot.h"
#include "game/dirq.h"
#include "game/game.h"
#include "game/display.h"
#include "game/mproc.h"
#include "game/screen_wipe.h"

#include "machine/images.h"
#include "machine/machine.h"
#include "native/native.h"
#include "video/blitter.h"
#include "video/screen.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

namespace wwf::game {
// The game's own combo display reset (lifebar_messages.cpp); the test aid below runs it at one frame.
void reset_combo_display(gsp_t *c, uint32_t side, uint32_t number, uint32_t owner);
}

namespace wwf {

namespace {

// Board wiring (orig/WRESTLE2.ASM get_but_val_cur, MAIN.ASM): stick + punch/block/super punch in each player's SWITCH
// byte, kick/super kick in SWITCH2 (P1 bits 0/1, P2 bits 4/5), coins/starts/test/service in the COINS register.
enum : uint8_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kB1 = 16, kB2 = 32, kB3 = 64 };
enum : uint16_t { kCoin1 = 1, kCoin2 = 2, kStart1 = 4, kTest = 16, kStart2 = 32, kService = 64 };

struct Board {
    uint8_t player[2] = {0, 0}, sw2 = 0;
    uint16_t coins = 0;
};

Board wire(const ArcadeInput &in)
{
    Board b;
    for (int p = 0; p < 2; p++) {
        const uint16_t k = in.player[p];
        uint8_t s = 0;
        if (k & BTN_UP) s |= kUp;
        if (k & BTN_DOWN) s |= kDown;
        if (k & BTN_LEFT) s |= kLeft;
        if (k & BTN_RIGHT) s |= kRight;
        if (k & BTN_PUNCH) s |= kB1;
        if (k & BTN_BLOCK) s |= kB2;
        if (k & BTN_SUPER_PUNCH) s |= kB3;
        if (k & BTN_KICK) b.sw2 |= static_cast<uint8_t>(1u << (4 * p));
        if (k & BTN_SUPER_KICK) b.sw2 |= static_cast<uint8_t>(2u << (4 * p));
        if (k & BTN_START) b.coins |= p ? kStart2 : kStart1;
        b.player[p] = s;
    }
    if (in.coin1) b.coins |= kCoin1;
    if (in.coin2) b.coins |= kCoin2;
    if (in.test) b.coins |= kTest;
    if (in.service) b.coins |= kService;
    return b;
}

}  // namespace

struct Core::Impl {
    machine::Machine m;
    machine::ImageRom images;
    bool ready = false;
    std::vector<uint32_t> argb;
    // The wide picture (video/screen.h): the screen's draws per display page before the classic clip, the background
    // list and the objects, and the pixels they make. Presentation only - never hashed, saved or restored.
    std::array<std::vector<machine::WideCommand>, 2> wide_background, wide_objects;
    std::vector<uint16_t> wide_px;
    std::vector<uint32_t> wide_argb;
    std::vector<uint64_t> original_blocks;
    gsp_block_profile block_profile{};
    gsp_call_profile call_profile{};
    std::map<uint32_t, uint64_t> sync_calls;
    std::vector<uint8_t> gameplay_blocks;
    uint32_t attract_entry = 0, power_test = 0, service_entry = 0;
    bool entering_attract = false;
    struct Prof {
        std::map<uint32_t, std::array<uint64_t, 3>> by_pc;
        uint32_t last_pc = 0;
        uint64_t last_exec = 0, last_native = 0;
        std::map<uint32_t, uint64_t> frame_orig;
        void (*prev)(gsp_t *, void *) = nullptr;
        void *prev_user = nullptr;
    } dispatches;
    bool crosscheck = false, natives = false;
    uint16_t dip_on = 0;  // CoreConfig options in game bit order
    std::string video_error;
    uint64_t blits = 0, unmapped = 0;
    std::map<std::string, uint64_t> features;  // the rare ones (VRAM reads, masks); the per-blit ones in blit_counts
    enum BlitFeature {
        kScaleXShrink, kScaleXGrow, kScaleYShrink, kScaleYGrow, kFlipH, kFlipV, kFlipHScaled, kFlipVScaled,
        kWriteZero, kWriteNonZero, kConstZero, kConstNonZero, kPartX, kPartY, kNothingDrawn, kClippedX, kClippedY,
        kPage0, kPage1, kSkipStart, kSkipEnd, kBlitFeatures
    };
    uint64_t blit_counts[kBlitFeatures] = {};
    std::vector<audio::SoundEvent> sound_events;
    uint64_t sound_hash = 0xCBF29CE484222325ull;
    ArcadeInput input;
    uint32_t life_data_addr = 0;
    game::TrainingState training;
    std::vector<uint8_t> zeros = std::vector<uint8_t>(512 * 256, 0);  // the pixels of ROM addresses no image holds
    void (*intro_trace)(gsp_t *, void *) = nullptr;
    uint32_t dirq_addr = 0;
    // where the game waits for the display interrupt (run_frame): process_dispatch #lp2, dirq_wait's loop
    uint32_t idle_lp2 = 0, idle_dirqw = 0;
    bool frame_until_idle = true;
    uint64_t stretched = 0;  // chunks the frames were stretched by
    bool idle() const
    {
        if (m.process_frame.phase == game::ProcessFrame::waiting || m.process_frame.display_timer) return true;
        return m.cpu.pc == idle_lp2 || m.cpu.pc == idle_dirqw;
    }
    // the power-on's "press a button" wait (DIAG CTMP1 and the fudge_switches it calls): run_frame skips its periods
    uint32_t poll_lo = 0, poll_hi = 0, fudge_lo = 0, fudge_hi = 0;
    bool polling(uint32_t pc) const { return (pc >= poll_lo && pc < poll_hi) || (pc >= fudge_lo && pc < fudge_hi); }
    std::vector<std::pair<size_t, size_t>> game_skip;  // RAM byte ranges game_hash leaves out, sorted
    uint64_t dirq_taken = 0;
    std::string cmos_path;
    // for the symbol of a code address (reports, faults)
    std::vector<std::pair<uint32_t, std::string>> by_addr;
    uint32_t gamstate_addr = 0, procptrs_addr = 0, pu1_addr = 0, pu2_addr = 0;
    unsigned powerup_flags = 0;
    int gamstate = -1;

    const char *symbol_at(uint32_t addr, uint32_t &off) const
    {
        auto it = std::upper_bound(by_addr.begin(), by_addr.end(), addr,
                                   [](uint32_t a, const std::pair<uint32_t, std::string> &e) { return a < e.first; });
        if (it == by_addr.begin()) return nullptr;
        --it;
        off = addr - it->first;
        return it->second.c_str();
    }
    void save_cmos() const
    {
        if (cmos_path.empty()) return;
        if (FILE *f = std::fopen(cmos_path.c_str(), "wb")) {
            std::fwrite(m.cmos.data(), 1, machine::kCmosBytes, f);
            std::fclose(f);
        }
    }
    ~Impl()
    {
        if (ready) save_cmos();
    }
};

namespace {

// The original's waits for the display interrupt spin to the frame's end once they wait, changing nothing but the
// budget: process_dispatch #lp2 (move @dirqtimer,a0; jrz) until dirqtimer is not 0, dirqwlp (move @dirqtimer,a1;
// cmp a0,a1; jreq) until it is not a0. In a run without native code these blocks are entries that repeat in closed
// form: the registers, flags and budget the spin would end with (the block profiled once). When the wait is over
// they decline and the generated block runs and leaves.
uint32_t g_dirqtimer = 0, g_lp2 = 0, g_dirqw = 0;
int spin_lp2(gsp_t *c)
{
    const uint32_t t = gsp_ld(c, g_dirqtimer, 0);
    if (t != 0) return 0;
    gsp_profile_block(c, g_lp2);
    c->r[0] = t;
    GSP_NZ(c, t);
    c->v = 0;
    c->budget -= 2 * ((c->budget + 1) / 2);
    c->pc = g_lp2;
    return 1;
}
int spin_dirqw(gsp_t *c)
{
    const uint32_t t = gsp_ld(c, g_dirqtimer, 0);
    if (t != c->r[0]) return 0;
    gsp_profile_block(c, g_dirqw);
    c->r[1] = t;
    GSP_NZ(c, t);
    c->v = 0;
    gsp_sub(c, c->r[1], c->r[0], 0);
    c->budget -= 3 * ((c->budget + 2) / 3);
    c->pc = g_dirqw;
    return 1;
}

void account(Core::Impl &impl, const video::Blit &vb, const video::Surface &surf, const video::Window &win, int iw,
             int ih)
{
    impl.blits++;
    uint64_t *f = impl.blit_counts;
    const uint16_t sx = vb.scale_x ? vb.scale_x : video::kScale1x, sy = vb.scale_y ? vb.scale_y : video::kScale1x;
    if (sx > video::kScale1x) f[Core::Impl::kScaleXShrink]++;
    if (sx < video::kScale1x) f[Core::Impl::kScaleXGrow]++;
    if (sy > video::kScale1x) f[Core::Impl::kScaleYShrink]++;
    if (sy < video::kScale1x) f[Core::Impl::kScaleYGrow]++;
    if (vb.ctrl & video::kFlipH) f[Core::Impl::kFlipH]++;
    if (vb.ctrl & video::kFlipV) f[Core::Impl::kFlipV]++;
    if ((vb.ctrl & video::kFlipH) && sx != video::kScale1x) f[Core::Impl::kFlipHScaled]++;
    if ((vb.ctrl & video::kFlipV) && sy != video::kScale1x) f[Core::Impl::kFlipVScaled]++;
    if (vb.ctrl & video::kWriteZero) f[Core::Impl::kWriteZero]++;
    if (vb.ctrl & video::kWriteNonZero) f[Core::Impl::kWriteNonZero]++;
    if (vb.ctrl & video::kConstZero) f[Core::Impl::kConstZero]++;
    if (vb.ctrl & video::kConstNonZero) f[Core::Impl::kConstNonZero]++;
    if (vb.src.mask != 0xFF) impl.features["mask_" + std::to_string(vb.src.mask)]++;
    const bool part = vb.src_w > 0 && vb.src_h > 0;
    if (part && (vb.src_x > 0 || vb.src_w < iw)) f[Core::Impl::kPartX]++;
    if (part && (vb.src_y > 0 || vb.src_h < ih)) f[Core::Impl::kPartY]++;
    const int uw = video::scaled_size(part ? vb.src_w : iw, sx);
    const int uh = video::scaled_size(part ? vb.src_h : ih, sy);
    const video::Rect r = video::blit_rect(surf, win, vb);
    if (r.empty()) f[Core::Impl::kNothingDrawn]++;
    else if (r.x0 > vb.x || r.x1 < vb.x + uw - 1) f[Core::Impl::kClippedX]++;
    if (!r.empty() && (r.y0 > vb.y || r.y1 < vb.y + uh - 1)) f[Core::Impl::kClippedY]++;
    if (vb.y >= 256) f[Core::Impl::kPage1]++;
    else f[Core::Impl::kPage0]++;
}

// The board's input words (active low) from the engine's input.
uint16_t board_word(const Core::Impl &impl, int which)
{
    const Board b = wire(impl.input);
    switch (which) {
    case native::kInSwitch: return static_cast<uint16_t>(~(b.player[0] | b.player[1] << 8));
    case native::kInSwitch2: return static_cast<uint16_t>(~b.sw2);
    case native::kInCoins: return static_cast<uint16_t>(~b.coins);
    case native::kInHcount: return const_cast<machine::Machine &>(impl.m).next_hcount();  // one step, as a CPU read
    case native::kInVcount: return impl.m.vcount();
    default: {
        const machine::Machine &m = impl.m;
        const uint16_t d = m.skip_selftest ? static_cast<uint16_t>(m.dip & ~0x0002u) : m.dip;
        return m.free_play ? static_cast<uint16_t>(d & ~0x7000u) : d;
    }
    }
}

uint16_t engine_input(void *user, int which, uint32_t board_addr)
{
    auto *impl = static_cast<Core::Impl *>(user);
    const uint16_t v = board_word(*impl, which);
    if (impl->crosscheck && impl->video_error.empty() && which != native::kInHcount) {  // (a read steps HCOUNT)
        const uint16_t board = static_cast<uint16_t>(gsp_rd(&impl->m.cpu, board_addr, 16));
        if (board != v) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "input crosscheck: word %d (at %08X) engine %04X, board %04X", which,
                          static_cast<unsigned>(board_addr), v, board);
            impl->video_error = buf;
        }
    }
    return v;
}

void record_sound(void *user, audio::SoundEvent event)
{
    auto *impl = static_cast<Core::Impl *>(user);
    impl->sound_events.push_back(event);
    event.write_port_bytes([&](int byte) {
        impl->sound_hash = (impl->sound_hash ^ static_cast<uint32_t>(byte)) * 0x100000001B3ull;
    });
}

void sound_byte(void *user, int value)
{
    record_sound(user, {audio::SoundEvent::port_byte, value});
}

std::vector<int> sound_port_bytes(const std::vector<audio::SoundEvent> &events)
{
    std::vector<int> bytes;
    bytes.reserve(events.size());
    for (const auto event : events)
        event.write_port_bytes([&](int byte) { bytes.push_back(byte); });
    return bytes;
}

void vram_read(void *user, uint32_t pc, uint32_t addr, int)
{
    auto *impl = static_cast<Core::Impl *>(user);
    uint32_t off = 0;
    const char *sym = impl->symbol_at(pc, off);
    char key[160];
    const unsigned row = static_cast<unsigned>(addr >> 12);
    std::snprintf(key, sizeof key, "vram_read:%s+0x%X:%s", sym ? sym : "?", static_cast<unsigned>(off),
                  row == 0 ? "row0" : row < 256 ? "page0" : row < 512 ? "page1" : "beyond");
    impl->features[key]++;
}

// One DMA queue entry (the 12 register words DMAOFFST..DMASCALEY), drawn at once, by the board's rules: the registers
// keep the values, the DMA interrupt's pending bit is set when done; the image under the source address (SAG), the
// row skips of DMAOFFST (bit 6 of the control: low byte at the start, high byte at the end; else all at the end), flips
// drawn from the far edge, the window's full width = the bitmap's.
// The same entry drawn into the wide picture (video/screen.h) at that picture's place: different surface and window,
// the position moved by the offset the wide picture needs, and nothing counted (the wide picture is presentation, not
// the board: the blit counts and the crosscheck stay the classic path's).
void draw_entry(Core::Impl &impl, const uint16_t regs[12], const video::Surface &surf, const video::Window &win,
                int offset_x, int offset_y, bool counted)
{
    const uint16_t ctrl = regs[1];
    video::Blit vb;
    vb.ctrl = ctrl;
    vb.pal = regs[8];
    vb.color = regs[9];
    vb.scale_x = regs[10] ? regs[10] : video::kScale1x;
    vb.scale_y = regs[11] ? regs[11] : video::kScale1x;
    vb.x = static_cast<int16_t>(regs[4]) + offset_x;
    vb.y = static_cast<int16_t>(regs[5]) + offset_y;
    int hs = regs[6], vs = regs[7];
    const uint32_t sag = static_cast<uint32_t>(regs[3]) << 16 | regs[2];
    const machine::Image *im = impl.images.find(sag);
    if (!im) {
        // no image there: the ROM reads zeros, so only the zero-pixel modes draw (a plain rectangle, unflipped)
        if (counted) impl.unmapped++;
        if (!(ctrl & (video::kWriteZero | video::kConstZero))) return;
        if (hs <= 0 || vs <= 0 || hs > 512 || static_cast<long>(hs) * vs > static_cast<long>(impl.zeros.size())) return;
        vb.src = {impl.zeros.data(), hs, vs, hs, 0xFF};
        if (counted) account(impl, vb, surf, win, hs, vs);
        video::blit(surf, win, vb);
        return;
    }
    const uint32_t pix = (sag - im->sag) / 8;
    int sx = static_cast<int>(pix % im->width), sy = static_cast<int>(pix / im->width);
    if (hs <= 0 || vs <= 0) return;
    int start_skip = 0, end_skip = regs[0];
    if (ctrl & 0x40) {
        start_skip = regs[0] & 0xFF;
        end_skip = regs[0] >> 8;
    }
    if (counted) {
        if (start_skip) impl.blit_counts[Core::Impl::kSkipStart]++;
        if (end_skip) impl.blit_counts[Core::Impl::kSkipEnd]++;
    }
    hs -= end_skip;
    sx += start_skip;
    hs -= start_skip;
    if (sx + hs > im->width) hs = im->width - sx;
    if (sy + vs > im->height) vs = im->height - sy;
    if (hs <= 0 || vs <= 0) return;
    vb.src = {im->pixels, im->width, im->height, im->stride, im->mask};
    vb.src_x = sx;
    vb.src_y = sy;
    vb.src_w = hs;
    vb.src_h = vs;
    if (ctrl & video::kFlipH) vb.x -= video::scaled_size(hs, vb.scale_x) - 1;
    if (ctrl & video::kFlipV) vb.y -= video::scaled_size(vs, vb.scale_y) - 1;
    if (counted) account(impl, vb, surf, win, im->width, im->height);
    video::blit(surf, win, vb);
}

void draw_dma(void *user, const uint16_t regs[12])
{
    auto *impl = static_cast<Core::Impl *>(user);
    machine::Machine &m = impl->m;
    m.cpu.io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
    const uint16_t ctrl = regs[1];
    if (!(ctrl & 0x8000)) return;
    m.cpu.io[0x12] |= GSP_INT_X1;
    const video::Surface surf{m.fb.data(), machine::kBitmapW, machine::kBitmapH};
    const video::Window win{m.win_l <= 0 ? 0 : m.win_l, m.win_t, m.win_r >= 511 ? machine::kBitmapW - 1 : m.win_r,
                            m.win_b};
    draw_entry(*impl, regs, surf, win, 0, 0, true);
}

// The wide picture's description hooks (machine.h): one display page's lists per frame, in the game's order.
void wide_begin(void *user, int page)
{
    auto *impl = static_cast<Core::Impl *>(user);
    impl->wide_background[page & 1].clear();
    impl->wide_objects[page & 1].clear();
}

void wide_draw(void *user, const machine::WideCommand &command)
{
    auto *impl = static_cast<Core::Impl *>(user);
    auto &list = command.background ? impl->wide_background : impl->wide_objects;
    list[impl->m.wide_page & 1].push_back(command);
}

// The wide picture: the shown page's descriptions drawn into a surface of their own. The classic picture sits at
// video::kWideLeft in it (a bitmap column x lands at wide column x + kWideX) and the shown page's rows start at 0.
// Everything the game drew for that page before the classic clip is drawn, so the arena continues to the wide edges;
// a flat screen whose backdrop covers the classic frame only has that backdrop stretched across the picture. In a
// match the screen-relative sprites (the HUD) are pinned to the wide edges; other screens keep their layout.
// The wrestler select screen in the wide picture (the classic 4:3 picture keeps its layout): the big portraits keep
// their proportions and are fitted, centered, into their panels' inner areas above the name; the thumbnails are fitted,
// centered, into their grid cells; the selection frame takes the selected cell's rectangle. Identified from the
// objects' geometry (the screen's tiles, thumbnails, frame and name), not from a screen id.
struct SelectPlacement { bool active = false; int x = 0, y = 0, scale_x = 256, scale_y = 256; };

std::vector<SelectPlacement> select_layout(const std::vector<machine::WideCommand> &objects, int start_row)
{
    struct Item { size_t index; int x, y, w, h; };
    std::vector<Item> thumbs, tiles, frames, names;
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto words = objects[i].command.words();
        const int x = static_cast<int16_t>(words[4]) - video::kScreenX;
        const int y = static_cast<int16_t>(words[5]) - start_row;
        const int w = static_cast<int16_t>(words[6]);
        const int h = static_cast<int16_t>(words[7]);
        if (w <= 0 || h <= 0 || x + w <= 0 || x >= video::kScreenW || y + h <= 0 || y >= video::kScreenH) continue;
        const bool thumb = w >= 30 && w <= 38 && h >= 38 && h <= 44;
        const bool frame = w >= 36 && w <= 45 && h >= 42 && h <= 48;
        const bool tile = !thumb && !frame && w >= 25 && h >= 28 && w * h > 1000;
        if (thumb) thumbs.push_back({i, x, y, w, h});
        else if (frame) frames.push_back({i, x, y, w, h});
        else if (tile) tiles.push_back({i, x, y, w, h});
        if (h <= 12 && w >= 25 && y >= 160) names.push_back({i, x, y, w, h});
    }
    std::vector<SelectPlacement> out(objects.size());
    if (thumbs.size() < 2 || tiles.size() < 2) return out;
    const auto wide = [](int v) {
        return static_cast<int>(std::lround(v * static_cast<double>(video::kWideW) / video::kScreenW));
    };
    int grid_left = video::kWideW, grid_right = 0;
    for (const Item &t : thumbs) {
        const int cx = wide(t.x);
        grid_left = std::min(grid_left, cx);
        grid_right = std::max(grid_right, cx + wide(40));
    }
    int name_y = video::kScreenH;
    for (const Item &n : names) name_y = std::min(name_y, n.y);
    if (name_y >= video::kScreenH) name_y = 176;
    struct Block { int x, y, w, h; };
    // The select screen's two panels are the plates at classic columns 4..208 and 208..404.
    const auto panel = [&](int x0, int x1, bool right_of_grid) {
        Block b{wide(x0) + 4, 4, wide(x1) - wide(x0) - 8, name_y - 4 - 4};
        if (right_of_grid) {
            const int left = grid_right + 4;
            if (left > b.x) { b.w -= left - b.x; b.x = left; }
        } else {
            const int right = grid_left - 4;
            if (right < b.x + b.w) b.w = right - b.x;
        }
        return b;
    };
    const Block p1 = panel(4, 208, false), p2 = panel(208, 404, true);
    for (int half = 0; half < 2; ++half) {
        std::vector<const Item *> group;
        for (const Item &t : tiles)
            if ((t.x + t.w / 2 < video::kScreenW / 2) == (half == 0)) group.push_back(&t);
        if (group.empty()) continue;
        int mx = 1 << 20, my = 1 << 20, mr = 0, mb = 0;
        for (const Item *t : group) {
            mx = std::min(mx, t->x); my = std::min(my, t->y);
            mr = std::max(mr, t->x + t->w); mb = std::max(mb, t->y + t->h);
        }
        const Block &b = half == 0 ? p1 : p2;
        const int mw = mr - mx, mh = mb - my;
        if (mw <= 0 || mh <= 0 || b.w <= 16 || b.h <= 16) continue;
        const double s = std::min(static_cast<double>(b.w) / mw, static_cast<double>(b.h) / mh);
        const auto scale = static_cast<int>(std::floor(256.0 / s));
        for (const Item *t : group) {
            SelectPlacement &p = out[t->index];
            p.active = true;
            p.x = b.x + static_cast<int>(std::lround((t->x - mx) * s)) +
                  (b.w - static_cast<int>(std::lround(mw * s))) / 2;
            p.y = b.y + static_cast<int>(std::lround((t->y - my) * s)) +
                  (b.h - static_cast<int>(std::lround(mh * s))) / 2;
            p.scale_x = p.scale_y = scale;
        }
    }
    for (const Item &t : thumbs) {
        const int cell_w = wide(40), cell_h = 44;
        const double s = std::min(static_cast<double>(cell_w) / t.w, static_cast<double>(cell_h) / t.h);
        SelectPlacement &p = out[t.index];
        p.active = true;
        p.x = wide(t.x) + (cell_w - static_cast<int>(std::lround(t.w * s))) / 2;
        p.y = t.y + (cell_h - static_cast<int>(std::lround(t.h * s))) / 2;
        p.scale_x = p.scale_y = static_cast<int>(std::floor(256.0 / s));
    }
    for (const Item &f : frames) {
        const Item *cell = nullptr;
        for (const Item &t : thumbs)
            if (f.x <= t.x + t.w / 2 && f.x + f.w >= t.x + t.w / 2 &&
                f.y <= t.y + t.h / 2 && f.y + f.h >= t.y + t.h / 2) { cell = &t; break; }
        if (!cell) continue;
        const int cell_w = wide(40), cell_h = 44;
        SelectPlacement &p = out[f.index];
        p.active = true;
        p.x = wide(cell->x);
        p.y = cell->y;
        p.scale_x = static_cast<int>(std::lround(256.0 * f.w / cell_w));
        p.scale_y = static_cast<int>(std::lround(256.0 * f.h / cell_h));
    }
    for (const Item &n : names) {
        const Block &b = n.x + n.w / 2 < video::kScreenW / 2 ? p1 : p2;
        SelectPlacement &p = out[n.index];
        p.active = true;
        p.x = b.x + b.w / 2 - n.w / 2;
        p.y = n.y;
        p.scale_x = p.scale_y = 256;
    }
    // The layout above is in the wide picture's columns; the command's position is the classic screen's, which the
    // draw offsets by kWideLeft.
    for (SelectPlacement &p : out)
        if (p.active) p.x -= video::kWideLeft;
    return out;
}

void render_wide(Core::Impl &impl)
{
    machine::Machine &m = impl.m;
    const int start_row = m.screen.start_row;
    const int page = start_row >= 256 ? 1 : 0;
    std::fill(impl.wide_px.begin(), impl.wide_px.end(), uint16_t{0});
    const video::Surface surf{impl.wide_px.data(), video::kWideW, video::kWideH};
    const video::Window win{0, 0, video::kWideW - 1, video::kWideH - 1};
    const bool match = impl.gamstate == 4;
    const uint32_t stretch = static_cast<uint32_t>((256.0 * video::kScreenW) / video::kWideW + 0.5);
    // The background layer twice: at its classic place (the arena's camera blocks reach the edges) or stretched over
    // the whole picture (a flat screen's art stops at the classic frame).
    const auto draw_background = [&](bool stretch_wide) {
        for (const machine::WideCommand &entry : impl.wide_background[page]) {
            auto words = entry.command.words();
            int offset_x = video::kWideX;
            if (stretch_wide) {
                const int screen_x = static_cast<int16_t>(words[4]) - video::kScreenX;
                const auto wide_x = static_cast<uint32_t>(
                    static_cast<int>(std::lround(screen_x * static_cast<double>(video::kWideW) / video::kScreenW)));
                words[4] = static_cast<uint16_t>(wide_x);
                words[10] = static_cast<uint16_t>(stretch);
                offset_x = 0;
            }
            draw_entry(impl, words.data(), surf, win, offset_x, -start_row, false);
        }
    };
    draw_background(false);
    // The wide picture's sides: measure the fill of the drawn background, not the sprites' rectangles — a logo drawn
    // over a black bar is not a backdrop. A screen whose own background does not fill both side bands gets the whole
    // background stretched to the picture (nothing else is: the portraits, logos and the HUD keep their classic places
    // and proportions); the arena's background fills the sides and stays exactly where the camera put it.
    {
        const int kSide = video::kWideLeft;
        double left = 0.0, right = 0.0;
        for (int y = 0; y < video::kWideH; ++y) {
            const uint16_t *row = &impl.wide_px[static_cast<size_t>(y) * video::kWideW];
            for (int x = 0; x < kSide; ++x) left += row[x] != 0;
            for (int x = video::kWideW - kSide; x < video::kWideW; ++x) right += row[x] != 0;
        }
        const double band = static_cast<double>(kSide) * video::kWideH;
        if (left < band * 0.25 || right < band * 0.25) {
            std::fill(impl.wide_px.begin(), impl.wide_px.end(), uint16_t{0});
            draw_background(true);
        }
    }
    const bool select_screen = impl.gamstate == eq::game::INSELECT;
    const std::vector<SelectPlacement> select =
        select_screen ? select_layout(impl.wide_objects[page], start_row) : std::vector<SelectPlacement>{};
    for (size_t index = 0; index < impl.wide_objects[page].size(); ++index) {
        const machine::WideCommand &entry = impl.wide_objects[page][index];
        auto words = entry.command.words();
        if (index < select.size() && select[index].active) {
            words[4] = static_cast<uint16_t>(select[index].x + video::kScreenX);
            words[5] = static_cast<uint16_t>(select[index].y + start_row);
            words[10] = static_cast<uint16_t>(select[index].scale_x);
            words[11] = static_cast<uint16_t>(select[index].scale_y);
            draw_entry(impl, words.data(), surf, win, video::kWideX, -start_row, false);
            continue;
        }
        if (entry.panel && (words[1] & 0x8000)) {
            // A manual-queue panel: a flat fill (a flash, a fade, a wipe) covers the whole wide picture; a panel with
            // a picture in it (the banner's plate) keeps its classic width at the wide picture's left edge.
            const int x0 = static_cast<int16_t>(words[4]);
            const int width = static_cast<int16_t>(words[6]);
            if (x0 <= video::kScreenX && x0 + width >= video::kScreenX + video::kScreenW) {
                const uint32_t sag = static_cast<uint32_t>(words[3]) << 16 | words[2];
                const bool flat = impl.images.find(sag) == nullptr;
                words[4] = static_cast<uint16_t>(video::kScreenX - video::kWideLeft);
                if (flat) words[10] = static_cast<uint16_t>(stretch);
            }
        } else if (match && (entry.flags & eq::display::M_SCRNREL)) {
            const int x0 = static_cast<int16_t>(words[4]);
            const int width = static_cast<int16_t>(words[6]);
            const int center = x0 - video::kScreenX + width / 2;
            if (center < video::kScreenW / 2 - 30)
                words[4] = static_cast<uint16_t>(x0 - video::kWideLeft);
            else if (center > video::kScreenW / 2 + 30)
                words[4] = static_cast<uint16_t>(x0 + video::kWideLeft);
        }
        draw_entry(impl, words.data(), surf, win, video::kWideX, -start_row, false);
    }
    video::wide_to_argb(impl.wide_px.data(), m.screen.colors, impl.wide_argb.data());
}

// run_frame: a frame the game is not done with goes on in steps of kStretchChunk instructions, kStretchMax at most
// (only a game that never waits again reaches it): both fixed, not parts of a frame, so where a frame ends does not
// depend on the instructions per frame.
constexpr int32_t kStretchChunk = 16384;
constexpr int64_t kStretchMax = 4000000;
constexpr int kWrestlerProcs = 7;
constexpr uint32_t kWrestlerNumBits = 0x590;  // PLYR.EQU WRESTLERNUM in a wrestler process

// The crash fix of buddy mode (kept, the user's decision): a drone given wrestler number 7, which does not exist,
// becomes 6 (Doink).
void crash_fix(Core::Impl &impl)
{
    gsp_t *c = &impl.m.cpu;
    if (impl.procptrs_addr)
        for (int i = 0; i < kWrestlerProcs; i++) {
            const uint32_t p = game::wrestler_at_slot(c, impl.procptrs_addr + 32u * static_cast<uint32_t>(i));
            if (p >= 0x01000000u && p + kWrestlerNumBits + 16 < 0x01400000u && gsp_rd(c, p + kWrestlerNumBits, 16) == 7)
                gsp_wr(c, p + kWrestlerNumBits, 16, 6);
        }
    for (const uint32_t a : {0x010E9DD0u, 0x010EB150u})  // the buddy drones' WRESTLERNUM bytes
        if (gsp_rd(c, a, 8) == 7) gsp_wr(c, a, 8, 6);
}

// The frame: frame_insns instructions of the CPU; the display interrupt at the line the game set (DPYINT, 254 when
// unset) of the 289 - taken by the engine (native DIRQ) when the CPU would take it at once.
// The old frame (--fixed-frame): instructions up to the display interrupt's line (DPYINT), the interrupt, the rest of
// the frame; the game's course depends on the instructions per frame (input lands in the middle of a tick).
bool run_frame_fixed(Core::Impl &impl, int di_line)
{
    machine::Machine &m = impl.m;
    gsp_t *c = &m.cpu;
    const int32_t first = static_cast<int32_t>(static_cast<int64_t>(m.frame_insns) * di_line / machine::kLinesPerFrame);
    crash_fix(impl);
    if (impl.powerup_flags && impl.pu1_addr && impl.pu2_addr)
        for (const uint32_t a : {impl.pu1_addr, impl.pu2_addr}) gsp_wr(c, a, 32, gsp_rd(c, a, 32) | impl.powerup_flags);
    gsp_run(c, first);
    if (c->stop) return false;
    crash_fix(impl);
    impl.gamstate = impl.gamstate_addr ? static_cast<int>(gsp_rd(c, impl.gamstate_addr, 16)) : -1;
    c->io[0x12] |= GSP_INT_DI;
    int32_t rest = m.frame_insns - first;
    if (impl.dirq_addr && rest > 0 && game::display_interrupt_ready(c)) {
        c->budget = rest;
        gsp_trap(c, 10, c->pc);
        if (c->pc == impl.dirq_addr) {
            impl.dirq_taken++;
            game::frame_interrupt(c);
        }
        c->executed += static_cast<uint64_t>(rest - c->budget);
        rest = c->budget;
    }
    if (rest > 0) gsp_run(c, rest);
    if (c->stop) return false;
    m.frames++;
    return true;
}

void finish_intro_trace(Core::Impl &impl)
{
    if (impl.m.cpu.trace == impl.intro_trace) impl.m.cpu.trace = nullptr;
    if (impl.dispatches.prev == impl.intro_trace) impl.dispatches.prev = nullptr;
}

bool run_frame(Core::Impl &impl)
{
    machine::Machine &m = impl.m;
    gsp_t *c = &m.cpu;
    int di_line = c->io[0x0A];
    if (di_line <= 0 || di_line >= machine::kLinesPerFrame) di_line = 254;
    if (!impl.frame_until_idle) return run_frame_fixed(impl, di_line);
    // The frame opens with the display interrupt (DIRQ: page flip, input, the game's tick timer), the input of the
    // frame already there; then the CPU runs until the game waits for the next one (process_dispatch #lp2,
    // dirq_wait), a whole frame's instructions, more if the game is not done (kStretchMax at most). So everything
    // the game does in a tick sees the same input and its course does not depend on the CPU timing model
    // (docs/AUDIT.md 4); the arcade's slowdown in a crowded frame is not modelled. VCOUNT starts at the
    // interrupt's line.
    crash_fix(impl);
    if (impl.powerup_flags && impl.pu1_addr && impl.pu2_addr)
        for (const uint32_t a : {impl.pu1_addr, impl.pu2_addr}) gsp_wr(c, a, 32, gsp_rd(c, a, 32) | impl.powerup_flags);
    m.vcount_base = static_cast<int32_t>(static_cast<int64_t>(m.frame_insns) * di_line / machine::kLinesPerFrame);
    c->io[0x12] |= GSP_INT_DI;
    auto &frame = m.process_frame;
    const bool first_tick = frame.phase == game::ProcessFrame::starting;
    if (first_tick) frame.phase = game::ProcessFrame::external;
    const bool queue_waited = frame.phase == game::ProcessFrame::waiting;
    if (queue_waited) frame.phase = game::ProcessFrame::dispatching;
    const auto display_timer = frame.display_timer;
    frame.display_timer.reset();
    bool resumed_display_wait = false;
    bool irq_returned = false;
    int32_t budget = m.frame_insns;
    if (impl.dirq_addr && game::display_interrupt_ready(c)) {
        c->budget = budget;
        auto irq = game::interrupt_state(c);
        if (frame.phase != game::ProcessFrame::disabled && game::can_deliver_display_tick(irq, c, impl.dirq_addr)) {
            impl.dirq_taken++;
            irq_returned = game::deliver_display_tick(c, impl.dirq_addr, irq);
        } else {
            gsp_trap(c, 10, c->pc);
            if (c->pc == impl.dirq_addr) {
                impl.dirq_taken++;
                irq_returned = game::handle_frame_interrupt(c, irq);
            }
        }
        c->executed += static_cast<uint64_t>(budget - c->budget);
        budget = c->budget;
    }
    if ((first_tick || display_timer || queue_waited) && irq_returned && budget > 0 && !c->stop &&
        !c->trace && !c->block_profile && game::drain_pending_dma(c, c->pc)) {
        c->budget = budget;
        const auto previous_slice = c->running_slice;
        c->running_slice = GSP_FRAME_SLICE;
        if (first_tick) game::start_frame_queue(c);
        else if (display_timer) {
            resumed_display_wait = true;
            game::resume_display_wait(c, *display_timer);
        }
        else game::resume_frame_queue(c);
        c->running_slice = previous_slice;
        c->executed += static_cast<uint64_t>(budget - c->budget);
        budget = c->budget;
    }
    if (display_timer && !resumed_display_wait) game::release_screen_wait_to_cpu(c);
    if (budget > 0) gsp_run(c, budget);
    if (c->stop) return false;
    if (!impl.idle()) {  // (interrupts off too: start-up, the self-test - the interrupt waits for them)
        const int32_t chunk = kStretchChunk;
        // The power-on's "press a button" wait (CMOS_WAIT: DIAG CTMP1 calling fudge_switches) polls the switches with
        // interrupts off, so each of its frames runs to kStretchMax. The loop writes nothing but the watchdog and
        // its call's return address (the same each time) and reads switches fixed for the frame: once the CPU at a
        // chunk's end is as it was some chunks before, those chunks repeat to the frame's end. Whole periods of them
        // are skipped with what they do to the budget, VCOUNT and the counters; the machine ends exactly as if run.
        struct Point {
            uint32_t r[32], pc, st;
            uint8_t f[8];
            int32_t budget;
            bool operator==(const Point &o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
        };
        std::vector<Point> seen;
        auto point = [c] {
            Point p;
            std::memset(&p, 0, sizeof p);
            std::memcpy(p.r, c->r, sizeof p.r);
            p.pc = c->pc;
            p.st = c->st_rest;
            const uint8_t f[8] = {c->n, c->c, c->z, c->v, c->fs[0], c->fs[1], c->fe[0], c->fe[1]};
            std::memcpy(p.f, f, sizeof f);
            p.budget = c->budget;
            return p;
        };
        for (int64_t spent = 0; spent < kStretchMax && !impl.idle(); spent += chunk) {
            const int64_t used = static_cast<int64_t>(m.frame_insns) - c->budget + m.vcount_base;
            m.vcount_base = static_cast<int32_t>(used - (m.frame_insns - chunk));
            impl.stretched++;
            gsp_run(c, chunk);
            if (c->stop) return false;
            if (!impl.polling(c->pc) || (c->io[0x11] & c->io[0x12])) {
                seen.clear();
                continue;
            }
            const Point now = point();
            size_t period = 0;
            for (size_t i = seen.size(); i-- > 0;)
                if (seen[i] == now) {
                    period = seen.size() - i;
                    break;
                }
            if (!period) {
                seen.push_back(now);
                continue;
            }
            // the period's chunks (the last `period` points end them: their budgets left)
            const int64_t left = (kStretchMax - (spent + chunk) + chunk - 1) / chunk;  // chunks still to run
            const int64_t skip = left / static_cast<int64_t>(period);
            if (skip == 0) continue;  // less than a period to go: run it
            int64_t per_vcount = 0, per_exec = 0;
            for (size_t k = seen.size() - period + 1; k <= seen.size(); k++) {
                const int32_t end = k < seen.size() ? seen[k].budget : now.budget;
                per_vcount += chunk - end;
                per_exec += chunk - end;
            }
            m.vcount_base = static_cast<int32_t>(m.vcount_base + skip * per_vcount);
            c->executed += static_cast<uint64_t>(skip * per_exec);
            impl.stretched += static_cast<uint64_t>(skip * static_cast<int64_t>(period));
            spent += skip * static_cast<int64_t>(period) * chunk;
            seen.clear();
        }
    }
    m.vcount_base = 0;
    crash_fix(impl);
    impl.gamstate = impl.gamstate_addr ? static_cast<int>(gsp_rd(c, impl.gamstate_addr, 16)) : -1;
    m.frames++;
    if (impl.intro_trace && m.frames > 1500) finish_intro_trace(impl);
    return true;
}

uint64_t mix(uint64_t h, const void *data, size_t n)
{
    const unsigned char *p = static_cast<const unsigned char *>(data);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t v;
        std::memcpy(&v, p + i, 8);
        h = (h ^ v) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

}  // namespace

Core::Core() : impl_(new Impl) {}
Core::~Core() = default;


bool Core::init(const CoreConfig &cfg, std::string &error)
{
    config_ = cfg;
    Impl &impl = *impl_;
    machine::Machine &m = impl.m;
    if (!m.init(cfg.prog_dir, error)) return false;
    if (cfg.natives && (!m.bind_gameplay_audio(error) || !m.bind_process_pool(error) ||
                        !m.bind_object_pool(error) || !m.bind_draw_queue(error) || !m.bind_palette_state(error) ||
                        !m.bind_frame_timing(error) || !m.bind_roster(error) || !m.bind_fighter_motion(error))) return false;
    if (!impl.images.load(cfg.gen_dir, cfg.img_dir, error)) return false;
    if (!cfg.art_dir.empty() &&
        !impl.images.load_art(cfg.art_dir, [&](const char *n) { return m.symbol(n); }, m.rom.data(),
                             m.rom.size(), error)) return false;
    impl.life_data_addr = m.symbol("life_data");
    impl.ready = true;
    impl.cmos_path = cfg.cmos_path;
    if (!cfg.cmos_path.empty())
        if (FILE *f = std::fopen(cfg.cmos_path.c_str(), "rb")) {
            const size_t n = std::fread(m.cmos.data(), 1, machine::kCmosBytes, f);
            (void)n;
            std::fclose(f);
        }
    m.skip_selftest = cfg.skip_selftest;
    m.free_play = cfg.free_play;
    impl.dip_on = cfg.dip_on;
    m.dip = 0xffff;
    for (int b = 0; b < 16; b++)
        if (cfg.dip_on & (1u << b)) m.dip = static_cast<uint16_t>(m.dip & ~(1u << ((b & 8) | (7 - (b & 7)))));
    // the game's secret options: bit 7 (buddy mode) is a computer buddy for player 1, bit 8 one for player 2; both
    // make the game's own buddy mode
    const unsigned buddy = ((cfg.powerups >> 7) & 1u) | (((cfg.powerups >> 8) & 1u) << 1);
    impl.powerup_flags = (cfg.powerups & 0x7Fu) | (buddy == 3 ? 128u : 0u);
    for (const auto &[name, a] : m.symbols) impl.by_addr.push_back({a, name});
    std::sort(impl.by_addr.begin(), impl.by_addr.end());
    impl.gamstate_addr = m.symbol("GAMSTATE");
    impl.procptrs_addr = m.symbol("process_ptrs");
    impl.pu1_addr = m.symbol("p1powerup_request");
    impl.pu2_addr = m.symbol("p2powerup_request");
    impl.crosscheck = cfg.video_crosscheck;
    impl.intro_trace = m.cpu.trace;
    impl.dirq_addr = cfg.natives ? m.symbol("DIRQ") : 0;
    {
        // game_hash: the processes (MPROC.EQU: PSPTR..PWAKE, the stack from PSDATA 400h / SPSDATA 1080h to the end of
        // the block, 600h / 1380h bits; 150 processes, 7 super-processes), the DMA queue, dma_bog
        // PSPTR..PWAKE (40h..100h): the stack pointer, the registers saved over a sleep (A8-A11: the process's locals,
        // kept its own way by native code) and the wake address
        constexpr uint32_t kPrcSiz = 0x600, kSprcSiz = 0x1380, kPsptr = 0x40, kPdata = 0x100, kPsdata = 0x400,
                           kSpsdata = 0x1080;
        constexpr int kNproc = 150, kSnproc = 7;
        auto bits = [&](uint32_t lo, uint32_t hi) {
            impl.game_skip.push_back({(lo - machine::kRamBase) / 8, (hi - machine::kRamBase) / 8});
        };
        const uint32_t prc = m.symbol("PRCSTR"), sprc = m.symbol("SPRCSTR");
        if (!prc || sprc != prc + kNproc * kPrcSiz) {
            error = "the process blocks (PRCSTR, SPRCSTR) are not laid out as MPROC.EQU says";
            return false;
        }
        for (int i = 0; i < kNproc; i++) {
            const uint32_t b = prc + static_cast<uint32_t>(i) * kPrcSiz;
            bits(b + kPsptr, b + kPdata);
            bits(b + kPsdata, b + kPrcSiz);
        }
        for (int i = 0; i < kSnproc; i++) {
            const uint32_t b = sprc + static_cast<uint32_t>(i) * kSprcSiz;
            bits(b + kPsptr, b + kPdata);
            bits(b + kSpsdata, b + kSprcSiz);
        }
        for (const char *name : {"dmaq0", "dma_bog"}) {
            const uint32_t a = m.symbol(name);
            auto it = std::upper_bound(impl.by_addr.begin(), impl.by_addr.end(), a,
                                       [](uint32_t v, const auto &e) { return v < e.first; });  // the next symbol
            if (!a || it == impl.by_addr.end()) {
                error = std::string("game_hash: no ") + name;
                return false;
            }
            bits(a, it->first);
        }
        // above the game's last variable: free RAM and the system stack (SYS.EQU STCKST 13F73E0h, growing down)
        uint32_t last = 0;
        for (const auto &[a, name] : impl.by_addr)
            if (a >= machine::kRamBase && a < machine::kRamEnd) last = std::max(last, a);
        bits(last + 32, machine::kRamEnd);
        std::sort(impl.game_skip.begin(), impl.game_skip.end());
    }
    impl.frame_until_idle = !cfg.fixed_frame;
    m.process_frame = {};
    if (cfg.natives && cfg.free_play && cfg.skip_selftest && impl.frame_until_idle) {
        m.process_frame.phase = game::ProcessFrame::external;
        m.process_frame.legacy_return = m.symbol("WRESTLE::mainlp.after_process_dispatch");
        if (!m.process_frame.legacy_return) { error = "missing main process continuation"; return false; }
    }
    impl.idle_dirqw = m.symbol("dirqwlp");
    if (const uint32_t pd = m.symbol("process_dispatch"))
        for (const auto &[a, name] : impl.by_addr)
            if (a > pd && a < pd + 0x800 && name.size() > 4 && name.compare(name.size() - 4, 4, "#lp2") == 0) {
                impl.idle_lp2 = a;
                break;
            }
    impl.poll_lo = m.symbol("CTMP1");
    impl.poll_hi = m.symbol("CTMP0");
    impl.fudge_lo = m.symbol("fudge_switches");
    impl.fudge_hi = m.symbol("fudge_switches_diag");
    if (!(impl.poll_lo < impl.poll_hi && impl.fudge_lo < impl.fudge_hi)) impl.poll_lo = impl.poll_hi = impl.fudge_lo = impl.fudge_hi = 0;
    if (impl.frame_until_idle && (!impl.idle_lp2 || !impl.idle_dirqw)) {
        error = "the game's wait for the display interrupt (process_dispatch #lp2, dirqwlp) is not in the symbols";
        return false;
    }
    m.user = &impl;
    m.dma_draw = draw_dma;
    m.wide_begin = wide_begin;
    m.wide_draw = wide_draw;
    m.sound_byte = sound_byte;
    m.sound_event = record_sound;
    m.vram_read = vram_read;
    impl.natives = cfg.natives;
    game::training = cfg.training_mode && cfg.natives ? &impl.training : nullptr;
    game::private_coop = cfg.private_coop;
    game::coop_cpu_teammate = false;  // the lobby sets it per session; a new session starts without it
    m.direct_video = cfg.natives;
    native::set_input_words(cfg.natives ? engine_input : nullptr, &impl);
    if (cfg.natives) {
        const machine::Machine *mp = &m;
        if (!native::register_all([mp](const char *name) { return mp->symbol(name); }, error,
                                  cfg.skip_selftest && cfg.free_play)) return false;
    } else {
        game::clear_natives();
        g_dirqtimer = m.symbol("dirqtimer");
        g_lp2 = impl.idle_lp2;
        g_dirqw = impl.idle_dirqw;
        if (g_dirqtimer && g_lp2 && g_dirqw &&
            !(game::register_native(g_lp2, 1, spin_lp2, "the display interrupt's wait (closed form)") &&
              game::register_native(g_dirqw, 1, spin_dirqw, "the display interrupt's wait (closed form)"))) {
            error = "cannot register the closed-form waits";
            return false;
        }
    }
    if (cfg.natives || (cfg.skip_selftest && cfg.free_play)) {
        const auto start = m.symbol("P_START"), cont = m.symbol("P_CONT");
        if (!start || !cont || !m.symbol("update_credit_msg") ||
            !game::register_native(start, 1, game::free_player_entry, "free-play start") ||
            !game::register_native(cont, 1, game::free_player_entry, "free-play continue")) {
            error = "cannot bind free-play player entry";
            return false;
        }
    }
    impl.argb.assign(static_cast<size_t>(kScreenW) * kScreenH, 0xFF000000u);
    impl.wide_px.assign(static_cast<size_t>(video::kWideW) * video::kWideH, 0);
    impl.wide_argb.assign(static_cast<size_t>(video::kWideW) * video::kWideH, 0xFF000000u);
    return true;
}


bool Core::restart()
{
    auto cmos = impl_->m.cmos;
    impl_ = std::make_unique<Impl>();
    if (!init(config_, error_)) return false;
    impl_->m.cmos.swap(cmos);
    return true;
}

bool Core::in_training() const
{
    return game::training != nullptr && game::training->player_mask != 0;
}

bool Core::step(const ArcadeInput &in)
{
    Impl &impl = *impl_;
    machine::Machine &m = impl.m;
    const Board b = wire(in);
    m.player[0] = b.player[0];
    m.player[1] = b.player[1];
    m.player[2] = b.sw2;
    m.player[3] = 0;
    m.coin_bits = b.coins;
    impl.input = in;
    if (in_training()) impl.input.player[impl.training.player_mask == 1 ? 1 : 0] &= ~BTN_START;
    if (m.frames == 0 && m.skip_selftest && m.free_play && m.cpu.pc == m.symbol("init_prog")) {
        if (!game::start_free_play(*this, impl.m, impl.natives, impl.dip_on, error_)) {
            impl.ready = false;  // keep the on-disk settings if startup failed partway
            return false;
        }
        finish_intro_trace(impl);  // Free play has bypassed both diagnostic waits.
    }
    const bool ran = run_frame(impl);
    // the page shown: in a native run the display interrupt told the engine (Screen::show), else the register says
    const int reg_row = video::Screen::row_of(m.cpu.io[0x09]);
    if (!impl.natives) m.screen.start_row = reg_row;
    if (impl.crosscheck && impl.video_error.empty() && m.screen.start_row != reg_row)
        impl.video_error = "screen crosscheck: the engine shows row " + std::to_string(m.screen.start_row) +
                           ", the display start register row " + std::to_string(reg_row);
    if (!impl.video_error.empty()) {
        error_ = impl.video_error + " (frame " + std::to_string(m.frames) + ")";
        return false;
    }
    if (!ran) {
        uint32_t off = 0;
        const char *sym = impl.symbol_at(m.cpu.fault_pc, off);
        char buf[256];
        std::snprintf(buf, sizeof buf, "core fault at frame %llu: %s (pc %08X %s+0x%X)",
                      static_cast<unsigned long long>(m.frames), m.cpu.fault ? m.cpu.fault : "unknown fault",
                      static_cast<unsigned>(m.cpu.fault_pc), sym ? sym : "?", static_cast<unsigned>(off));
        error_ = buf;
        return false;
    }
    if (in_training() && impl.life_data_addr) {
        // The training meters stay full for both fighters: from the first frame and after every spend.
        const unsigned human = (impl.training.player_mask & 2u) ? 1u : 0u;
        for (unsigned number : {human, 2u})
            game::wr_word(&m.cpu, impl.life_data_addr + number * eq::lifebar_asm::PLT_SIZE +
                                      eq::lifebar_asm::PLT_COMBO_SIZE, game::kFullCombo);
    }
    if (config_.force_combo_reset_frame >= 0 && impl.natives &&
        static_cast<long>(m.frames) == config_.force_combo_reset_frame) {
        game::reset_combo_display(&m.cpu, 0, 0, 0);  // the test aid: the training/HUD reset path
    }
    return true;
}

const uint32_t *Core::frame_argb()
{
    impl_->m.screen.to_argb(impl_->argb.data());
    return impl_->argb.data();
}

const uint32_t *Core::frame_argb_wide()
{
    Impl &impl = *impl_;
    const int page = impl.m.screen.start_row >= 256 ? 1 : 0;
    if (impl.wide_background[page].empty() && impl.wide_objects[page].empty()) return nullptr;
    render_wide(impl);
    return impl.wide_argb.data();
}

uint64_t Core::state_hash() const
{
    const machine::Machine &m = impl_->m;
    const gsp_t &c = m.cpu;
    uint64_t h = 0xCBF29CE484222325ull;
    m.visit_snapshot_ram([&](const void *bytes, size_t n) { h = mix(h, bytes, n); });
    h = mix(h, m.cmos.data(), machine::kCmosBytes);
    h = mix(h, c.r, sizeof c.r);
    h = mix(h, &c.pc, sizeof c.pc);
    const uint8_t flags[8] = {c.n, c.c, c.z, c.v, c.fs[0], c.fs[1], c.fe[0], c.fe[1]};
    h = mix(h, flags, sizeof flags);
    h = mix(h, &c.st_rest, sizeof c.st_rest);
    h = mix(h, &m.hcount_seed, sizeof m.hcount_seed);
    h = mix(h, c.io, sizeof c.io);
    h = mix(h, m.dma, sizeof m.dma);
    const int win[4] = {m.win_l, m.win_t, m.win_r, m.win_b};
    h = mix(h, win, sizeof win);
    h = mix(h, &m.screen.start_row, sizeof m.screen.start_row);
    h = mix(h, &impl_->sound_hash, sizeof impl_->sound_hash);
    h = mix(h, m.colram.data(), m.colram.size() * 2);
    h = mix(h, m.fb.data(), m.fb.size() * 2);
    return h;
}

// The game's state: RAM without what only the way it runs leaves there (the processes' stacks, stack pointers and
// registers saved over a sleep,
// the DMA queue, the debug load meter), CMOS, the picture, the palette and the sound board's bytes. Code that does
// what the original does in another way (native C++) must keep exactly this the same (docs/AUDIT.md 4).
uint64_t Core::game_hash() const
{
    const machine::Machine &m = impl_->m;
    uint64_t h = 0xCBF29CE484222325ull;
    size_t at = 0;
    const auto mix_ram = [&](const void *bytes, size_t n) { h = mix(h, bytes, n); };
    for (const auto &[lo, hi] : impl_->game_skip) {
        if (lo > at) m.visit_game_ram(at, lo, mix_ram);
        at = hi;
    }
    if (at < m.ram.size()) m.visit_game_ram(at, m.ram.size(), mix_ram);
    return h ^ (visible_hash() * 0x9E3779B97F4A7C15ull);
}

Core::GameHashParts Core::game_hash_parts() const
{
    const machine::Machine &m = impl_->m;
    const auto h0 = 0xCBF29CE484222325ull;
    GameHashParts p{};
    p.ram = h0;
    size_t at = 0;
    const auto mix_ram = [&](const void *bytes, size_t n) { p.ram = mix(p.ram, bytes, n); };
    for (const auto &[lo, hi] : impl_->game_skip) {
        if (lo > at) m.visit_game_ram(at, lo, mix_ram);
        at = hi;
    }
    if (at < m.ram.size()) m.visit_game_ram(at, m.ram.size(), mix_ram);
    p.cmos = mix(h0, m.cmos.data(), machine::kCmosBytes);
    p.screen_row = mix(h0, &m.screen.start_row, sizeof m.screen.start_row);
    p.sound = mix(h0, &impl_->sound_hash, sizeof impl_->sound_hash);
    p.colram = mix(h0, m.colram.data(), m.colram.size() * 2);
    p.fb = mix(h0, m.fb.data(), m.fb.size() * 2);
    return p;
}

uint64_t Core::visible_hash() const
{
    const machine::Machine &m = impl_->m;
    uint64_t h = 0xCBF29CE484222325ull;
    h = mix(h, m.cmos.data(), machine::kCmosBytes);
    h = mix(h, &m.screen.start_row, sizeof m.screen.start_row);
    h = mix(h, &impl_->sound_hash, sizeof impl_->sound_hash);
    h = mix(h, m.colram.data(), m.colram.size() * 2);
    h = mix(h, m.fb.data(), m.fb.size() * 2);
    return h;
}

std::string Core::native_report() const
{
    const auto &cpu = impl_->m.cpu;
    return native::report(cpu.executed) +
           "CPU frame dispatches " + std::to_string(cpu.frame_dispatches) +
           "\nCPU synchronous dispatches " + std::to_string(cpu.sync_dispatches) +
           "\nCPU synchronous calls " + std::to_string(cpu.sync_calls) +
           "\nCPU traps " + std::to_string(cpu.traps) + "\n";
}
uint32_t Core::symbol(const char *name) const { return impl_->m.symbol(name); }
void Core::poke32(uint32_t addr, uint32_t value) { gsp_wr(&impl_->m.cpu, addr, 32, value); }
uint32_t Core::peek32(uint32_t addr) const
{
    auto &m = impl_->m;
    if (m.cpu.process_ram_base && addr >= m.cpu.process_ram_base) {
        const auto index = game::ProcessPool::index_at(addr - m.cpu.process_ram_base);
        if (index < game::ProcessPool::count) {
            const auto &wait = m.processes.slots[index].button_wait;
            if (wait && addr == wait->stack) return game::legacy_button_wait_return(wait->exit);
        }
    }
    return gsp_rd(&m.cpu, addr, 32);
}
uint64_t Core::frame_count() const { return impl_->m.frames; }
uint64_t Core::blit_count() const { return impl_->blits; }
uint64_t Core::frame_dispatches() const { return impl_->m.cpu.frame_dispatches; }
bool Core::used_virtual_cpu() const
{
    const auto &cpu = impl_->m.cpu;
    return cpu.frame_dispatches || cpu.sync_dispatches || cpu.sync_calls || cpu.traps;
}
std::vector<int> Core::take_sound_bytes()
{
    return sound_port_bytes(take_sound_events());
}

std::vector<audio::SoundEvent> Core::take_sound_events()
{
    std::vector<audio::SoundEvent> out;
    out.swap(impl_->sound_events);
    return out;
}
std::string Core::blit_features() const
{
    static const char *const names[Impl::kBlitFeatures] = {
        "scale_x_shrink", "scale_x_grow", "scale_y_shrink", "scale_y_grow", "flip_h", "flip_v", "flip_h_scaled",
        "flip_v_scaled", "write_zero", "write_nonzero", "const_zero", "const_nonzero", "part_x", "part_y",
        "nothing_drawn", "clipped_x", "clipped_y", "page_0", "page_1", "skip_start", "skip_end"};
    std::map<std::string, uint64_t> all = impl_->features;
    for (int i = 0; i < Impl::kBlitFeatures; i++)
        if (impl_->blit_counts[i]) all[names[i]] += impl_->blit_counts[i];
    std::string out;
    for (const auto &[name, n] : all) out += name + " " + std::to_string(n) + "\n";
    if (impl_->dirq_addr) out += "dirq_taken_by_engine " + std::to_string(impl_->dirq_taken) + "\n";
    return out;
}
int Core::game_state() const { return impl_->gamstate; }
void Core::set_frame_insns(int32_t n) { impl_->m.frame_insns = n; }

void Core::enable_original_block_profile()
{
    static_assert(machine::kRomBase == GSP_CODE_BASE);
    impl_->original_blocks.assign(GSP_CODE_WORDS, 0);
    impl_->block_profile.counts = impl_->original_blocks.data();
    impl_->m.cpu.block_profile = &impl_->block_profile;
}

bool Core::enable_gameplay_block_profile()
{
    auto &i = *impl_;
    i.attract_entry = symbol("attract_mode");
    i.power_test = symbol("POWERTST");
    i.service_entry = symbol("DIAGSP");
    if (!i.attract_entry || !i.power_test || !i.service_entry || !i.gamstate_addr) return false;
    i.gameplay_blocks.assign(GSP_CODE_WORDS, 0);
    i.block_profile.start = i.attract_entry;
    i.block_profile.user = &i;
    i.block_profile.started = [](void *user) {  // attract_mode is native code
        auto &i = *static_cast<Impl *>(user);
        i.block_profile.start = 0;
        i.entering_attract = true;
    };
    i.block_profile.observe = [](void *user, uint32_t address) {
        auto &i = *static_cast<Impl *>(user);
        if (address == i.power_test || address == i.service_entry) {
            i.block_profile.start = i.attract_entry;
            return;
        }
        if (address == i.attract_entry) {
            i.block_profile.start = 0;
            i.entering_attract = true;
        }
        namespace G = eq::game;
        const auto state = gsp_rd(&i.m.cpu, i.gamstate_addr, 16);
        if (state == G::INAMODE) i.entering_attract = false;
        // attract_mode blanks the screen and sleeps before writing its first GAMSTATE.
        unsigned phase = 1;
        if (!i.entering_attract) {
            if (state == G::INSELECT) phase = 2;
            else if (state == G::INGAME) phase = 4;
            else if (state < G::INAMODE || state > G::INPREGAME2) return;
        }
        i.gameplay_blocks[(address - GSP_CODE_BASE) >> 4] |= phase;
    };
    i.m.cpu.block_profile = &i.block_profile;
    return true;
}

void Core::enable_sync_call_profile()
{
    auto &i = *impl_;
    i.sync_calls.clear();
    i.call_profile = {&i, [](void *user, uint32_t address) {
        ++static_cast<Impl *>(user)->sync_calls[address];
    }};
    i.m.cpu.call_profile = &i.call_profile;
}

bool Core::write_sync_call_profile(const std::string &path) const
{
    auto *file = std::fopen(path.c_str(), "w");
    if (!file) return false;
    std::fputs("address\tcalls\tsymbol\n", file);
    for (const auto &[address, calls] : impl_->sync_calls) {
        uint32_t offset = 0;
        const char *name = impl_->symbol_at(address, offset);
        std::fprintf(file, "%08X\t%llu\t%s\n", address, static_cast<unsigned long long>(calls),
                     name && !offset ? name : "");
    }
    const bool ok = !std::ferror(file);
    return std::fclose(file) == 0 && ok;
}

bool Core::write_gameplay_block_profile(const std::string &path) const
{
    auto *file = std::fopen(path.c_str(), "w");
    if (!file) return false;
    for (unsigned word = 0; word < impl_->gameplay_blocks.size(); ++word) {
        if (const auto phases = impl_->gameplay_blocks[word])
            std::fprintf(file, "%08X %u\n", GSP_CODE_BASE + word * 16, unsigned(phases));
    }
    const bool ok = !std::ferror(file);
    return std::fclose(file) == 0 && ok;
}

bool Core::write_original_block_profile(const std::string &path) const
{
    std::FILE *file = std::fopen(path.c_str(), "w");
    if (!file) return false;
    for (unsigned word = 0; word < impl_->original_blocks.size(); ++word) {
        const auto visits = impl_->original_blocks[word];
        if (!visits) continue;
        const auto address = GSP_CODE_BASE + 16 * word;
        uint32_t offset = 0;
        const auto name = impl_->symbol_at(address, offset);
        std::fprintf(file, "%08X %llu %s+0x%X\n", address, static_cast<unsigned long long>(visits),
                     name ? name : "?", offset);
    }
    const bool ok = !std::ferror(file);
    return std::fclose(file) == 0 && ok;
}

void Core::enable_dispatch_profile()
{
    gsp_t &c = impl_->m.cpu;
    impl_->dispatches.prev = c.trace;
    impl_->dispatches.prev_user = c.trace_user;
    c.trace_user = &impl_->dispatches;
    c.trace = [](gsp_t *cpu, void *user) {
        auto &p = *static_cast<Impl::Prof *>(user);
        if (p.prev) p.prev(cpu, p.prev_user);
        auto &prev = p.by_pc[p.last_pc];
        prev[1] += cpu->executed - p.last_exec;
        prev[2] += native::native_insns - p.last_native;
        const uint64_t orig = (cpu->executed - p.last_exec) - (native::native_insns - p.last_native);
        if (orig) p.frame_orig[p.last_pc] += orig;
        p.last_pc = cpu->pc;
        p.last_exec = cpu->executed;
        p.last_native = native::native_insns;
        p.by_pc[cpu->pc][0]++;
    };
}

Core::FrameOriginal Core::take_frame_original()
{
    FrameOriginal r;
    std::map<std::string, uint64_t> by_name;
    for (const auto &[pc, n] : impl_->dispatches.frame_orig) {
        r.total += n;
        uint32_t off = 0;
        const char *sym = impl_->symbol_at(pc, off);
        by_name[sym ? sym : "?"] += n;
        if (n > r.top) {
            r.top = n;
            r.top_name = sym ? sym : "?";
        }
    }
    std::vector<std::pair<uint64_t, std::string>> names;
    for (const auto &[name, n] : by_name) names.push_back({n, name});
    std::sort(names.rbegin(), names.rend());
    for (const auto &[n, name] : names) {
        if (!r.all.empty()) r.all += ';';
        r.all += name + "=" + std::to_string(n);
    }
    impl_->dispatches.frame_orig.clear();
    return r;
}

bool Core::write_dispatch_profile(const std::string &path) const
{
    std::vector<std::pair<uint64_t, uint32_t>> v;
    for (const auto &d : impl_->dispatches.by_pc) v.push_back({d.second[0], d.first});
    std::sort(v.rbegin(), v.rend());
    FILE *f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    for (const auto &e : v) {
        uint32_t off = 0;
        const char *sym = impl_->symbol_at(e.second, off);
        const auto &a = impl_->dispatches.by_pc.at(e.second);
        std::fprintf(f, "%12llu %08X %s+0x%X insns %llu native %llu\n", static_cast<unsigned long long>(e.first),
                     static_cast<unsigned>(e.second), sym ? sym : "?", static_cast<unsigned>(off),
                     static_cast<unsigned long long>(a[1]), static_cast<unsigned long long>(a[2]));
    }
    std::fclose(f);
    return true;
}
// The core's own state after the machine's: what the game's state hash takes besides the machine (the sound so far,
// the picture's first row) and the sound bytes not taken yet.
bool Core::save_state(const std::string &path)
{
    std::string extra;
    const auto put = [&](const void *p, size_t n) { extra.append(static_cast<const char *>(p), n); };
    put(&impl_->sound_hash, sizeof impl_->sound_hash);
    put(&impl_->m.screen.start_row, sizeof impl_->m.screen.start_row);
    const auto bytes = sound_port_bytes(impl_->sound_events);
    const uint32_t n = static_cast<uint32_t>(bytes.size());
    put(&n, 4);
    if (n) put(bytes.data(), bytes.size() * sizeof(int));
    if (game::training) put(&impl_->training, sizeof impl_->training);
    return impl_->m.save_state(path, extra);
}
bool Core::load_state(const std::string &path)
{
    std::string extra;
    if (!impl_->m.load_state(path, &extra)) return false;
    size_t at = 0;
    const auto get = [&](void *p, size_t n) {
        if (n > extra.size() - at) return false;
        std::memcpy(p, extra.data() + at, n);
        at += n;
        return true;
    };
    uint32_t n = 0;
    if (!get(&impl_->sound_hash, sizeof impl_->sound_hash) ||
        !get(&impl_->m.screen.start_row, sizeof impl_->m.screen.start_row) || !get(&n, 4))
        return false;
    if (n > (extra.size() - at) / sizeof(int)) return false;
    impl_->sound_events.clear();
    impl_->sound_events.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        int value;
        if (!get(&value, sizeof value)) return false;
        impl_->sound_events.push_back({audio::SoundEvent::port_byte, value});
    }
    impl_->training = {};
    // Older snapshots predate the third choice.
    if (game::training && at != extra.size() && !get(&impl_->training, sizeof impl_->training)) return false;
    auto &m = impl_->m;
    auto &frame = m.process_frame;
    if (frame.phase != game::ProcessFrame::disabled) {
        frame.phase = game::ProcessFrame::external;
        frame.display_timer.reset();
        frame.transition.reset();
        if (m.cpu.pc == impl_->idle_dirqw) {
            frame.display_timer = m.cpu.r[game::A0];
            game::restore_screen_transition(&m.cpu);
        }
        const auto slot = m.cpu.r[game::SP];
        if (m.cpu.pc == impl_->idle_lp2 && slot >= machine::kRamBase && slot <= machine::kRamEnd - 32 &&
            !(slot & 31) && game::rd_long(&m.cpu, slot) == frame.legacy_return) {
            frame.phase = game::ProcessFrame::waiting;
            frame.return_slot = slot;
        }
    }
    // Either game frame wait in a free-play save is past board startup.
    if (m.free_play && m.skip_selftest && (m.cpu.pc == impl_->idle_lp2 || m.cpu.pc == impl_->idle_dirqw))
        finish_intro_trace(*impl_);
    // The wide picture's lists belong to the scene that was loaded away from: the restored scene's first frame
    // rebuilds them (draw_display_frame clears the page's lists), and until then there is no wide picture to show
    // (frame_argb_wide returns null and the caller shows the classic one), never an object of the old scene.
    for (auto &list : impl_->wide_background) list.clear();
    for (auto &list : impl_->wide_objects) list.clear();
    return true;
}

}  // namespace wwf

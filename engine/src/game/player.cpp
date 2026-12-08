// The standalone game's front-end: the Core API (src/core.h) on the game's own modules. The
// reference's src/core_machine.cpp keeps the translated code's machine; this front-end has no CPU
// and no translated modules: it boots the free-play edition (game/boot.cpp), runs the game's entry
// table (game/frame.cpp), and uses the game's RAM/device/board/state modules. Its executable links
// neither the CPU (cpu.cpp, machine.cpp) nor the reference's front-end.
#include "core.h"
#include "game/training.h"
#include "game/private_coop.h"
#include "game/select_navigation.h"
#include "xlat/eq.h"

#include "game/boot.h"
#include "game/execution.h"
#include "game/frame.h"
#include "game/native_entries.h"
#include "game/mproc.h"
#include "game/ram_access.h"
#include "game/screen_wipe.h"
#include "game/state_access.h"
#include "game/state_bind.h"
#include "game/state_io.h"
#include "machine/images.h"
#include "machine/machine.h"
#include "native/native.h"
#include "video/blitter.h"

#include <algorithm>
#include <array>
#include <cstdio>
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
    game::FrameCycle cycle;
    bool ready = false, natives = false;
    unsigned dip_on = 0;
    uint32_t pu1_addr = 0, pu2_addr = 0;
    std::vector<uint32_t> argb;
    // The wide picture (video/screen.h): the screen's draws per display page before the classic clip, the background
    // list and the objects, and the pixels they make. Presentation only - never hashed, saved or restored.
    std::array<std::vector<machine::WideCommand>, 2> wide_background, wide_objects;
    std::vector<uint16_t> wide_px;
    std::vector<uint32_t> wide_argb;
    std::vector<std::pair<size_t, size_t>> game_skip;  // RAM byte ranges game_hash leaves out, sorted
    std::vector<uint8_t> zeros = std::vector<uint8_t>(512 * 256, 0);  // the pixels of ROM addresses no image holds
    std::vector<uint64_t> original_blocks;
    std::vector<uint8_t> gameplay_blocks;
    std::map<uint32_t, uint64_t> sync_calls;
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
    // for the symbol of a code address (reports, faults)
    std::vector<std::pair<uint32_t, std::string>> by_addr;
    // where the game waits for the display interrupt: process_dispatch #lp2, dirq_wait's loop
    uint32_t idle_lp2 = 0, idle_dirqw = 0;
    uint32_t gamstate_addr = 0, procptrs_addr = 0;
    std::string cmos_path;
    std::string video_error;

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
uint16_t board_word(Core::Impl &impl, int which)
{
    const Board b = wire(impl.input);
    switch (which) {
    case native::kInSwitch: return static_cast<uint16_t>(~(b.player[0] | b.player[1] << 8));
    case native::kInSwitch2: return static_cast<uint16_t>(~b.sw2);
    case native::kInCoins: return static_cast<uint16_t>(~b.coins);
    case native::kInHcount: return impl.m.next_hcount();  // one step, as a CPU read
    case native::kInVcount: return impl.m.vcount();
    default: {
        const machine::Machine &m = impl.m;
        const uint16_t d = m.skip_selftest ? static_cast<uint16_t>(m.dip & ~0x0002u) : m.dip;
        return m.free_play ? static_cast<uint16_t>(d & ~0x7000u) : d;
    }
    }
}

uint16_t engine_input(void *user, int which, uint32_t)
{
    return board_word(*static_cast<Core::Impl *>(user), which);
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
// Everything the game drew for that page before the classic clip is drawn, so the arena continues to the wide edges.
// In a match the screen-relative sprites (the HUD) are pinned to the wide edges: the left half's elements move left by
// the extra width, the right half's to the right, centered prompts stay centered; other screens keep their layout.
// The wrestler select screen in the wide picture (the classic 4:3 picture keeps its layout): the big portraits keep
// their proportions and are fitted, centered, into their panels' inner areas above the name; the thumbnails are fitted,
// centered, into their grid cells; the selection frame takes the selected cell's rectangle. Identified from the
// objects' geometry (the screen's tiles, thumbnails, frame and name), not from a screen id.
namespace {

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

} // namespace

void render_wide(Core::Impl &impl)
{
    machine::Machine &m = impl.m;
    const int start_row = m.screen.start_row;
    const int page = start_row >= 256 ? 1 : 0;
    std::fill(impl.wide_px.begin(), impl.wide_px.end(), uint16_t{0});
    const video::Surface surf{impl.wide_px.data(), video::kWideW, video::kWideH};
    const video::Window win{0, 0, video::kWideW - 1, video::kWideH - 1};
    const bool match = impl.cycle.gamstate == 4;
    const uint32_t stretch = static_cast<uint32_t>((256.0 * video::kScreenW) / video::kWideW + 0.5);
    // The background layer twice: at its classic place (the arena's camera blocks reach the edges) or stretched over
    // the whole picture (a flat screen's art stops at the classic frame).
    const auto draw_background = [&](bool stretch_wide) {
        for (const machine::WideCommand &entry : impl.wide_background[page]) {
            auto words = entry.command.words();
            if (std::getenv("WWF_WIDE_OBJ")) {
                const uint32_t sag = static_cast<uint32_t>(words[3]) << 16 | words[2];
                std::fprintf(stderr, "bgobj x%d y%d w%d h%d sag %08x\n",
                             static_cast<int16_t>(words[4]), static_cast<int16_t>(words[5]),
                             static_cast<int16_t>(words[6]), static_cast<int16_t>(words[7]), sag);
            }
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
    const bool select_screen = impl.cycle.gamstate == eq::game::INSELECT;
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
Core::~Core()
{
    if (game::training == &impl_->training) game::training = nullptr;
}

bool Core::init(const CoreConfig &cfg, std::string &error)
{
    config_ = cfg;
    Impl &impl = *impl_;
    machine::Machine &m = impl.m;
    if (!game::initialize_state(m, cfg.prog_dir, error)) return false;
    if (!impl.images.load(cfg.gen_dir, cfg.img_dir, error)) return false;
    if (!cfg.art_dir.empty() &&
        !impl.images.load_art(cfg.art_dir, [&](const char *n) { return game::symbol(m, n); }, m.rom.data(),
                             m.rom.size(), error)) return false;
    impl.life_data_addr = game::symbol(m, "life_data");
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
    impl.natives = cfg.natives;
    game::training = cfg.training_mode && cfg.natives ? &impl.training : nullptr;
    game::private_coop = cfg.private_coop;
    game::coop_cpu_teammate = false;  // the lobby sets it per session; a new session starts without it
    impl.dip_on = cfg.dip_on;
    m.dip = 0xffff;
    for (int b = 0; b < 16; b++)
        if (cfg.dip_on & (1u << b)) m.dip = static_cast<uint16_t>(m.dip & ~(1u << ((b & 8) | (7 - (b & 7)))));
    // the game's secret options: bit 7 (buddy mode) is a computer buddy for player 1, bit 8 one for player 2; both
    // make the game's own buddy mode
    const unsigned buddy = ((cfg.powerups >> 7) & 1u) | (((cfg.powerups >> 8) & 1u) << 1);
    impl.cycle.powerup_flags = (cfg.powerups & 0x7Fu) | (buddy == 3 ? 128u : 0u);
    for (const auto &[name, a] : m.symbols) impl.by_addr.push_back({a, name});
    std::sort(impl.by_addr.begin(), impl.by_addr.end());
    impl.cycle.gamstate_address = impl.gamstate_addr = game::symbol(m, "GAMSTATE");
    impl.procptrs_addr = game::symbol(m, "process_ptrs");
    impl.pu1_addr = game::symbol(m, "p1powerup_request");
    impl.pu2_addr = game::symbol(m, "p2powerup_request");
    impl.cycle.procptrs_address = impl.procptrs_addr;
    impl.cycle.powerup_p1 = impl.pu1_addr;
    impl.cycle.powerup_p2 = impl.pu2_addr;
    impl.cycle.dirq_entry = cfg.natives ? game::symbol(m, "DIRQ") : 0;
    impl.cycle.idle_dirqw = game::symbol(m, "dirqwlp");
    if (const uint32_t pd = game::symbol(m, "process_dispatch"))
        for (const auto &[a, name] : impl.by_addr)
            if (a > pd && a < pd + 0x800 && name.size() > 4 && name.compare(name.size() - 4, 4, "#lp2") == 0) {
                impl.cycle.idle_lp2 = a;
                break;
            }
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
        const uint32_t prc = game::symbol(m, "PRCSTR"), sprc = game::symbol(m, "SPRCSTR");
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
            const uint32_t a = game::symbol(m, name);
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
    m.process_frame = {};
    if (cfg.natives && cfg.free_play && cfg.skip_selftest) {
        m.process_frame.phase = game::ProcessFrame::external;
        m.process_frame.legacy_return = game::symbol(m, "WRESTLE::mainlp.after_process_dispatch");
        if (!m.process_frame.legacy_return) {
            error = "missing main process continuation";
            return false;
        }
    }
    if (impl.natives) {
        if (!game::bind_state(m, error)) return false;
    }
    m.user = &impl;
    m.dma_draw = draw_dma;
    m.wide_begin = wide_begin;
    m.wide_draw = wide_draw;
    m.sound_byte = sound_byte;
    m.sound_event = record_sound;
    m.vram_read = vram_read;
    m.direct_video = cfg.natives;
    native::set_input_words(cfg.natives ? engine_input : nullptr, &impl);
    if (cfg.natives) {
        const machine::Machine *mp = &m;
        if (!native::register_all([mp](const char *name) { return game::symbol(*mp, name); }, error,
                                  cfg.skip_selftest && cfg.free_play)) return false;
    } else {
        game::clear_natives();
    }
    if (cfg.natives || (cfg.skip_selftest && cfg.free_play)) {
        const auto start = game::symbol(m, "P_START"), cont = game::symbol(m, "P_CONT");
        if (!start || !cont || !game::symbol(m, "update_credit_msg") ||
            !game::register_native(start, 1, game::free_player_entry, "free-play start") ||
            !game::register_native(cont, 1, game::free_player_entry, "free-play continue")) {
            error = "cannot bind free-play player entry";
            return false;
        }
    }
    game::reset_processor(m);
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
    if (m.frames == 0 && m.skip_selftest && m.free_play &&
        game::program_counter(&m.cpu) == game::symbol(m, "init_prog")) {
        if (!game::start_free_play(*this, m, impl.natives, impl.dip_on, error_)) {
            impl.ready = false;  // keep the on-disk settings if startup failed partway
            return false;
        }
    }
    const bool ran = game::run_frame(m, impl.cycle);
    // the page shown: the display interrupt told the engine (Screen::show)
    if (impl.video_error.empty() && !ran) {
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
    std::array<uint32_t, 32> registers;
    std::copy(std::begin(c.r), std::end(c.r), registers.begin());
    registers[GSP_SP] = game::stack_pointer(&c);
    h = mix(h, registers.data(), sizeof registers);
    const uint32_t pc = game::program_counter(&c);
    h = mix(h, &pc, sizeof pc);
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
// registers saved over a sleep, the DMA queue, the debug load meter), CMOS, the picture, the palette and the sound
// board's bytes. Code that does what the original does in another way (native C++) must keep exactly this the same.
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
uint32_t Core::symbol(const char *name) const { return game::symbol(impl_->m, name); }
void Core::poke32(uint32_t addr, uint32_t value) { game::write_raw(&impl_->m.cpu, addr, 32, value); }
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
    return game::read_raw(&m.cpu, addr, 32);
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
    if (impl_->cycle.dirq_entry) out += "dirq_taken_by_engine " + std::to_string(impl_->cycle.dirq_taken) + "\n";
    return out;
}
int Core::game_state() const { return impl_->cycle.gamstate; }
void Core::set_frame_insns(int32_t n) { impl_->m.frame_insns = n; }

// The profiles watch the machine's dispatcher; the standalone player runs C++ entries directly, so its
// block and dispatch profiles are empty and only the counters of the report are kept.
void Core::enable_original_block_profile() {}
bool Core::enable_gameplay_block_profile() { return false; }
void Core::enable_sync_call_profile() {}
bool Core::write_sync_call_profile(const std::string &path) const
{
    // The standalone player has no CPU dispatcher: the profile is the header with no targets, and the
    // acceptance scripts still read it to confirm that no synchronous calls happened.
    auto *file = std::fopen(path.c_str(), "w");
    if (!file) return false;
    std::fputs("address\tcalls\tsymbol\n", file);
    const bool ok = !std::ferror(file);
    return std::fclose(file) == 0 && ok;
}
bool Core::write_gameplay_block_profile(const std::string &) const { return true; }
bool Core::write_original_block_profile(const std::string &) const { return true; }
void Core::enable_dispatch_profile() {}

Core::FrameOriginal Core::take_frame_original() { return {}; }

bool Core::write_dispatch_profile(const std::string &) const { return true; }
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
    return game::save_state(impl_->m, path, extra);
}
bool Core::load_state(const std::string &path)
{
    std::string extra;
    if (!game::load_state(impl_->m, path, &extra)) return false;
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
        if (game::program_counter(&m.cpu) == impl_->cycle.idle_dirqw) {
            frame.display_timer = m.cpu.r[game::A0];
            game::restore_screen_transition(&m.cpu);
        }
        const auto slot = game::stack_pointer(&m.cpu);
        if (game::program_counter(&m.cpu) == impl_->cycle.idle_lp2 && slot >= machine::kRamBase &&
            slot <= machine::kRamEnd - 32 &&
            !(slot & 31) && game::rd_long(&m.cpu, slot) == frame.legacy_return) {
            frame.phase = game::ProcessFrame::waiting;
            frame.return_slot = slot;
        }
    }
    // The wide picture's lists belong to the scene that was loaded away from: the restored scene's first frame
    // rebuilds them (draw_display_frame clears the page's lists), and until then there is no wide picture to show
    // (frame_argb_wide returns null and the caller shows the classic one), never an object of the old scene.
    for (auto &list : impl_->wide_background) list.clear();
    for (auto &list : impl_->wide_objects) list.clear();
    return true;
}

}  // namespace wwf

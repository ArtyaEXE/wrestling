#include "front_menu.h"
#include "cmos_settings.h"
#include "renderer.h"
#include "game/training.h"
#include "game/private_coop.h"
// SDL.h (through renderer.h) renames main to SDL_main for its Windows entry point; here main is Page::main.
#ifdef main
#undef main
#endif
#include "xlat/eq.h"
#include "video/screen.h"
#include <SDL_scancode.h>
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <cstdio>
#include <random>

namespace wwf {
namespace {
using Pixels = std::vector<uint32_t>;
struct Setting { int id, maximum, default_value; };
constexpr Setting settings_rows[] = {
    {eq::audit::ADJDIFF, 10, 5}, {eq::audit::ADJSPEED, 5, 3}
};
constexpr int kLeftArrow = 223, kValue = 285, kRightArrow = 347;
// DCSSOUND.ASM wmania_tune and triple_sound entries C7/CB used by PROGRESS.ASM.
// The extracted 000B asset carries the theme loop. Use the second effects track
// for the pick so a quick cursor move can finish on the first.
constexpr int kTheme = 11, kStopMusic = 993, kCursor = 1456, kPick = 245;
constexpr int kGlowPhases = 10, kTicksPerPhase = 4;

int button_size(int pixels, bool compact)
{
    return compact ? pixels * 4 / 5 : pixels;
}

int word(std::istream &stream)
{
    unsigned char bytes[2]{};
    stream.read(reinterpret_cast<char *>(bytes), 2);
    return bytes[0] | (bytes[1] << 8);
}

bool read_pixels(std::istream &stream, Pixels &out, size_t count)
{
    std::vector<uint8_t> bytes(count * 2);
    if (!stream.read(reinterpret_cast<char *>(bytes.data()), bytes.size())) return false;
    out.resize(count);
    auto expand = [](unsigned v) { v &= 31; return (v << 3) | (v >> 2); };
    for (size_t i = 0; i < count; ++i) {
        unsigned c = bytes[2 * i] | (bytes[2 * i + 1] << 8);
        out[i] = c & 0x8000 ? 0 : (0xff000000 | expand(c >> 10) << 16 | expand(c >> 5) << 8 | expand(c));
    }
    return true;
}

} // namespace

int FrontMenu::item_count() const
{
    if (page_ == Page::controls) return 4 + (attacks_ ? KeyboardBindings::Count - KeyboardBindings::Punch : KeyboardBindings::Punch);
    if (paused()) return 3;
    if (page_ == Page::settings) return static_cast<int>(std::size(sections_)) + 1;
    if (page_ == Page::audio) return static_cast<int>(audio_levels_.size()) + 1;
    if (page_ == Page::gameplay) return static_cast<int>(values_.size()) + 1;
    if (page_ == Page::display) return kDisplayRows;
    return page_ == Page::main ? kMainItems : 2;
}

FrontMenu::Box FrontMenu::item_box(int i) const
{
    if (page_ == Page::controls) {
        if (i < 2) return {12 + i * 194, 29, 180, 27};
        if (i >= item_count() - 2) return {12 + (i - item_count() + 2) * 194, 202, 180, 27};
        return {23, 59 + (i - 2) * 23, 354, 23};
    }
    if (paused()) return {93, 32 + 72 * i, 215, 73};
    if (page_ == Page::main) {  // the settings' grid under the title: two columns, QUIT alone below
        if (i == kMainQuit) return {114, 190, 172, 58};
        return {12 + (i % 2) * 204, 70 + (i / 2) * 60, 172, 58};
    }
    if (page_ == Page::display) {
        if (i == kDisplayRows - 2) return display_button(0);  // APPLY, always visible
        if (i == kDisplayRows - 1) return display_button(1);  // BACK, always visible
        const int slot = i - display_top_;
        if (slot < 0 || slot >= 4) return {0, 0, 0, 0};
        return {27, 45 + slot * 34, 346, 32};  // four value rows of the scrolling list
    }
    if (!settings()) return {93 + (i & 1), 85 + 81 * i, 215, 73};
    if (i == item_count() - 1) return {114, 184, 172, 58};
    const int capacity = page_ == Page::settings ? 4 : 3;
    const int active = row_ == item_count() - 1 ? item_count() - 2 : row_;
    const int slot = i - active / capacity * capacity;
    if (slot < 0 || slot >= capacity) return {0, 0, 0, 0};
    if (page_ == Page::settings) {
        const int grid_rows = item_count() / 2;
        return {12 + (slot % 2) * 204, (grid_rows == 1 ? 65 : 40) + (slot / 2) * 74, 172, 58};
    }
    return {27, 49 + slot * 43, 346, 36};
}

bool FrontMenu::Sprite::read(std::istream &art)
{
    width = word(art);
    height = word(art);
    return width > 0 && width <= kScreenW && height > 0 && height <= kScreenH &&
           read_pixels(art, pixels, width * height);
}

void FrontMenu::sprite(const Sprite &img, int x, int y, bool compact)
{
    const int width = button_size(img.width, compact), height = button_size(img.height, compact);
    for (int j = std::max(0, -y); j < std::min(height, kScreenH - y); ++j)
        for (int i = std::max(0, -x); i < std::min(width, kScreenW - x); ++i) {
            const auto pixel = img.pixels[(j * img.height / height) * img.width + i * img.width / width];
            if (pixel) target()[(y + j) * kScreenW + x + i] = pixel;
        }
}

bool FrontMenu::read_settings()
{
    for (size_t i = 0; i < values_.size(); ++i) {
        uint32_t value;
        if (!cmos_get_adjust(core_, settings_rows[i].id, value, error_)) return false;
        values_[i] = value >= 1 && value <= static_cast<unsigned>(settings_rows[i].maximum)
                   ? static_cast<int>(value) : settings_rows[i].default_value;
    }
    return true;
}

bool FrontMenu::open(const std::string &gen_dir, const std::string &cmos_path)
{
    if (!cmos_path.empty()) {
        controls_path_ = cmos_path + ".controls";
        bindings_.load(controls_path_);
        audio_path_ = cmos_path + ".audio";
        std::ifstream saved(audio_path_);
        std::array<int, 3> levels;
        if (saved >> levels[0] >> levels[1] >> levels[2] &&
            std::all_of(levels.begin(), levels.end(), [](int n) { return n >= 0 && n <= 10; })) {
            audio_levels_ = levels;
        }
    }
    std::ifstream art(gen_dir + "/front_menu.rgb15", std::ios::binary);
    if (!read_pixels(art, background_, kScreenW * kScreenH)) {
        error_ = "Could not load front_menu.rgb15 from " + gen_dir;
        return false;
    }
    if (!title_.read(art) || !left_.read(art) || !right_.read(art)) {
        error_ = "Invalid menu artwork";
        return false;
    }
    for (auto &plate : plates_) {
        for (Sprite &frame : plate) {
            if (!frame.read(art)) {
                error_ = "Invalid CHOICBK artwork";
                return false;
            }
        }
    }
    for (Label &label : labels_) {
        label.width = word(art);
        label.height = word(art);
        if (label.width < 1 || label.width > 215 || label.height < 1 || label.height > 26 ||
            !read_pixels(art, label.colors[0], label.width * label.height) ||
            !read_pixels(art, label.colors[1], label.width * label.height)) {
            error_ = "Invalid label data in front_menu.rgb15";
            return false;
        }
    }
    if (!read_pixels(art, stone_image_, kScreenW * kScreenH)) {
        error_ = "Missing stone door artwork in front_menu.rgb15";
        return false;
    }
    if (!wait_for_attract()) return false;
    enter_main();
    return true;
}

bool FrontMenu::wait_for_attract()
{
    // Initialize CMOS and sample released Start switches before pausing attract mode.
    for (int i = 0; i < 600; ++i) {
        if (!core_.step({})) { error_ = core_.error(); return false; }
        if (i >= 4 && core_.game_state() == eq::game::INAMODE && read_settings()) {
            error_.clear();
            return true;
        }
    }
    error_ = "The game did not reach the main menu with initialized settings";
    return false;
}

std::vector<int> FrontMenu::take_sound_commands()
{
    std::vector<int> commands;
    commands.swap(sound_commands_);
    return commands;
}

void FrontMenu::enter_main()
{
    page_ = Page::main;
    row_ = 0;
    glow_tick_ = 0;
    dirty_ = true;
    sound_commands_ = {0, kTheme};
}

bool FrontMenu::can_pause() const
{
    return !background_.empty() && page_ == Page::game &&
           (core_.peek32(core_.symbol("GAMSTATE")) & 0xffff) == eq::game::INGAME;
}

void FrontMenu::start_selection(unsigned players)
{
    page_ = Page::starting;
    awaiting_coop_difficulty_ = coop_session_;
    start_players_ = players ? players : 1;
    start_ticks_ = 0;
    dirty_ = true;
}

void FrontMenu::focus(int row)
{
    if (row == row_) return;
    controls_message_.clear();
    confirm_reset_ = confirm_quit_ = false;
    row_ = row;
    dirty_ = true;
    sound_commands_.push_back(kCursor);
}

void FrontMenu::back()
{
    if (confirm_pending_) {
        revert_display_page();
        return;
    }
    if (transitioning()) return;
    if (paused()) {
        page_ = Page::game;
        return;
    }
    if (!settings()) return;
    if (page_ == Page::display) {
        // Back drops the unapplied draft: the page shows the confirmed settings again.
        display_candidate_ = display_ ? display_->display() : DisplayConfig{};
        display_message_.clear();
        dirty_ = true;
    }
    if (page_ == Page::settings) {
        change_with_stones(Page::main);
        return;
    }
    change_with_stones(Page::settings);
}

void FrontMenu::change_with_stones(Page target)
{
    after_stones_ = target;
    stone_area_ = page_ == Page::controls && target == Page::controls
        ? StoneTransition::Rect{10, 27, 380, 174} : StoneTransition::Rect{0, 0, kScreenW, kScreenH};
    stones_.start();
    sound_commands_.push_back(StoneTransition::whoosh); // DCSSOUND 35, screen-close whoosh
}

void FrontMenu::apply_destination()
{
    const Page source = page_;
    if (after_stones_ == Page::starting) return; // the grid is already being prepared
    if (after_stones_ == Page::main && source != Page::settings) {
        if (source == Page::pause && (!core_.restart() || !wait_for_attract())) {
            if (error_.empty()) error_ = core_.error();
            return;
        }
        enter_main();
        return;
    }
    page_ = after_stones_;
    if (page_ == Page::main) {
        row_ = kMainSettings;
        confirm_quit_ = false;
    }
    else if (page_ == Page::settings) {
        if (source == Page::main) section_ = 0;
        row_ = section_;
    } else if (source == Page::controls && page_ == Page::controls) {
        if (row_ == 0) {  // P1 keyboard -> P1 gamepad -> P2 keyboard -> P2 gamepad
            controls_pad_ = !controls_pad_;
            if (!controls_pad_) controls_player_ ^= 1;
        } else attacks_ = !attacks_;
    } else {
        row_ = controls_player_ = 0;
        controls_pad_ = false;
        attacks_ = confirm_reset_ = false;
        controls_message_.clear();
        if (page_ == Page::gameplay) read_settings();
    }
}

void FrontMenu::play_selection(unsigned players)
{
    const auto *old = picture();
    departure_.assign(old, old + kScreenW * kScreenH);
    if (wide_frame()) {  // the picture held while the doors close, as the wide composition of the same page
        compose_wide();
        wide_departure_ = wide_pixels_;
    }
    if (paused() && (!core_.restart() || !wait_for_attract())) {
        if (error_.empty()) error_ = core_.error();
        return;
    }
    sound_commands_.push_back(kStopMusic);
    change_with_stones(Page::starting);
    start_selection(players);
}

void FrontMenu::change_audio(int index, int delta)
{
    const int value = std::clamp(audio_levels_[index] + delta, 0, 10);
    if (audio_levels_[index] == value) return;
    audio_levels_[index] = value;
    dirty_ = true;
    if (page_ == Page::audio) sound_commands_.push_back(kCursor);
    if (audio_path_.empty()) return;

    const auto temp = audio_path_ + "." + std::to_string(std::random_device{}()) + ".tmp";
    std::ofstream saved(temp);
    saved << audio_levels_[0] << ' ' << audio_levels_[1] << ' ' << audio_levels_[2] << '\n';
    saved.close();
    std::error_code ec;
    if (saved) std::filesystem::rename(temp, audio_path_, ec);
    if (!saved || ec) {
        std::fprintf(stderr, "Could not save audio levels to %s\n", audio_path_.c_str());
        std::filesystem::remove(temp, ec);
    }
}

void FrontMenu::change_master(int delta)
{
    change_audio(0, delta);
}

void FrontMenu::change(int delta)
{
    if (page_ == Page::display) {
        change_display(row_, delta);
        return;
    }
    if (page_ == Page::audio) {
        change_audio(row_, delta);
        return;
    }
    const auto &setting = settings_rows[row_];
    const int value = std::clamp(values_[row_] + delta, 1, setting.maximum);
    if (value != values_[row_] && cmos_set_adjust(core_, setting.id, value, error_)) {
        sound_commands_.push_back(kCursor);
        values_[row_] = value;
        dirty_ = true;
    }
}

KeyboardBindings::Action FrontMenu::selected_action() const
{
    return static_cast<KeyboardBindings::Action>((attacks_ ? KeyboardBindings::Punch : KeyboardBindings::Up) + row_ - 2);
}

void FrontMenu::save_bindings(const KeyboardBindings &updated)
{
    if (updated.save(controls_path_)) {
        bindings_ = updated;
        sound_commands_.push_back(kPick);
    } else controls_message_ = "COULD NOT SAVE";
    dirty_ = true;
}

bool FrontMenu::capture_key(int scan)
{
    if (!capturing_) return false;
    controls_message_.clear();
    dirty_ = true;
    if (scan != SDL_SCANCODE_ESCAPE) {
        if (controls_pad_) return true;  // waiting for a pad button (Esc cancels)
        KeyboardBindings updated = bindings_;
        std::string moved;
        if (const char *message = updated.assign(controls_player_, selected_action(), scan, &moved)) {
            controls_message_ = message;
            return true;
        }
        save_bindings(updated);
        if (!moved.empty()) controls_message_ = "TAKEN FROM " + moved;
    }
    capturing_ = false;
    wait_release_ = true;
    return true;
}

bool FrontMenu::capture_pad(int input)
{
    if (!capturing_ || !controls_pad_) return false;
    controls_message_.clear();
    dirty_ = true;
    KeyboardBindings updated = bindings_;
    std::string moved;
    if (const char *message = updated.assign_pad(controls_player_, selected_action(), input, &moved)) {
        controls_message_ = message;
        return true;
    }
    save_bindings(updated);
    if (!moved.empty()) controls_message_ = "TAKEN FROM " + moved;
    capturing_ = false;
    wait_release_ = true;
    return true;
}

bool FrontMenu::cancel_capture()
{
    if (!capturing_) return false;
    capturing_ = false;
    wait_release_ = true;
    controls_message_.clear();
    dirty_ = true;
    return true;
}

void FrontMenu::activate_control()
{
    controls_message_.clear();
    dirty_ = true;
    if (row_ < 2) {
        change_with_stones(Page::controls);
        return;
    }
    if (row_ == item_count() - 2) {
        if (confirm_reset_) save_bindings(KeyboardBindings{});
        confirm_reset_ = !confirm_reset_;
        return;
    }
    if (controls_pad_ && KeyboardBindings::pad_fixed(selected_action())) {
        controls_message_ = "D PAD AND LEFT STICK";  // the pad's directions are not bound
        return;
    }
    capturing_ = true;
    sound_commands_.push_back(kPick);
}

void FrontMenu::controls_focus(uint16_t edge)
{
    const int count = item_count();
    const int reset = count - 2;
    if (edge & (BTN_LEFT | BTN_RIGHT)) {
        if (row_ < 2) focus(1 - row_);
        else if (row_ >= reset) focus(reset + (row_ == reset));
    } else if (edge & BTN_DOWN) {
        if (row_ < 2) focus(2);
        else if (row_ >= reset) focus(row_ - reset);
        else focus(row_ + 1);
    } else if (edge & BTN_UP) {
        if (row_ < 2) focus(reset + row_);
        else if (row_ >= reset) focus(reset - 1);
        else focus(row_ == 2 ? 0 : row_ - 1);
    }
}

void FrontMenu::activate()
{
    if (paused()) {
        if (row_ == 0) {
            back();
        } else {
            if (row_ == 1) play_selection(core_.peek32(core_.symbol("PSTATUS")) & 3u);
            else change_with_stones(Page::main);
        }
    } else if (page_ == Page::main) {
        if (row_ == kMainSettings) {
            change_with_stones(Page::settings);
            return;
        }
        sound_commands_.push_back(kPick);
        dirty_ = true;
        if (row_ == kMainQuit) {  // the first press asks, the second quits
            if (confirm_quit_) wants_quit_ = true;
            confirm_quit_ = !confirm_quit_;
            return;
        }
        if (row_ == kMainTraining) {
            // TRAINING: the one-player game whose play mode question starts with the third choice.
            game::training_requested = true;
            play_selection(1);
        } else if (row_ == kMainCoop) {
            // Private co-op: the session switch asks for the private lobby.
            wants_coop_ = true;
        } else {
            game::training_requested = false;
            play_selection(1);
        }
    } else if (page_ == Page::display && row_ == kDisplayRows - 2) {
        apply_display_page();
    } else if (page_ == Page::display && row_ == kDisplayRows - 1) {
        back();
    } else if (settings() && row_ == item_count() - 1) {
        back();
    } else if (page_ == Page::controls) {
        activate_control();
    } else if (page_ == Page::settings) {
        section_ = row_;
        if (sections_[section_].page == Page::display) enter_display_page();
        change_with_stones(sections_[section_].page);
    }
}

int FrontMenu::row_at(int x, int y) const
{
    if (page_ != Page::main && !settings() && !paused()) return -1;
    for (int i = 0; i < item_count(); ++i) {
        Box b = item_box(i);
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) return i;
    }
    return -1;
}

void FrontMenu::hover(int x, int y)
{
    if (transitioning() || capturing_) return;
    if (confirm_pending_) {
        const int hit = confirm_hit(x, y);
        if (hit >= 0 && hit != confirm_index_) {
            confirm_index_ = hit;
            sound_commands_.push_back(kCursor);
            dirty_ = true;
        }
        return;
    }
    int row = row_at(x, y);
    if (row >= 0) focus(row);
}

void FrontMenu::click(int x, int y)
{
    if (transitioning() || capturing_) return;
    if (confirm_pending_) {
        const int hit = confirm_hit(x, y);
        if (hit >= 0) {
            confirm_index_ = hit;
            if (hit == 0) keep_display_page();
            else revert_display_page();
        }
        return;
    }
    if (row_at(x, y) < 0) return;
    hover(x, y);
    if (page_ == Page::display) {
        if (row_ >= kDisplayRows - 2) {  // APPLY / BACK are buttons, not values
            activate();
            return;
        }
        const ValueRowLayout layout = value_row_layout(row_, display_value(row_));
        if (layout.left && x >= layout.left_x - 15 && x <= layout.left_x + 15) change(-1);
        else if (layout.right && x >= layout.right_x - 15 && x <= layout.right_x + 15) change(1);
        return;
    }
    if (details() && row_ < item_count() - 1) {
        const bool audio = page_ == Page::audio;
        const int value = audio ? audio_levels_[row_] : values_[row_];
        const ValueRowLayout layout = value_row_layout(labels_[audio ? PercentZero + value : One - 1 + value].width,
                                                       value > (audio ? 0 : 1),
                                                       value < (audio ? 10 : settings_rows[row_].maximum));
        if (layout.left && x >= layout.left_x - 15 && x <= layout.left_x + 15) change(-1);
        else if (layout.right && x >= layout.right_x - 15 && x <= layout.right_x + 15) change(1);
    } else activate();
}

void FrontMenu::loaded_game()
{
    if (background_.empty()) return;
    const auto state = core_.peek32(core_.symbol("GAMSTATE")) & 0xffff;
    if (state == eq::game::INAMODE || state == eq::game::INGAMEOVER) enter_main();
    else {
        sound_commands_ = {0};
        page_ = Page::game;
    }
    previous_ = held_[0] = held_[1] = 0;
    dirty_ = true;
}

bool FrontMenu::step(ArcadeInput in)
{
    if (confirm_pending_ && (!display_ || !display_->display_pending())) {
        // The window loop reverted the trial (or it was answered elsewhere): the page must show the confirmed mode.
        confirm_pending_ = false;
        if (display_) display_candidate_ = display_->display();
        dirty_ = true;
    }
    if (background_.empty()) return core_.step(in);
    if (!error_.empty()) return false;
    in.test = false;
    const auto host_keys = in.player[0];
    const uint16_t keys = page_ == Page::coop_difficulty ? host_keys : host_keys | in.player[1];
    const uint16_t edge = keys & ~previous_;
    previous_ = keys;
    // The shared confirmation dialog goes over whatever screen is up (a menu page or the match). It takes its
    // buttons' edges first; the game does not also act on the same press.
    if (confirm_pending_) {
        uint16_t used = 0;
        if (edge & (BTN_LEFT | BTN_RIGHT | BTN_UP | BTN_DOWN)) {
            confirm_index_ ^= 1;
            used |= edge & (BTN_LEFT | BTN_RIGHT | BTN_UP | BTN_DOWN);
            sound_commands_.push_back(kCursor);
            dirty_ = true;
        }
        if (edge & (BTN_START | BTN_PUNCH)) {
            used |= edge & (BTN_START | BTN_PUNCH);
            if (confirm_index_ == 0) keep_display_page();
            else revert_display_page();
        } else if (edge & BTN_BLOCK) {
            used |= BTN_BLOCK;
            revert_display_page();
        }
        for (int p = 0; p < 2; ++p) in.player[p] &= static_cast<uint16_t>(~used);
        dirty_ = true;  // the countdown changes every second
        if (page_ != Page::game) return true;  // the menu waits for the answer
    }
    if (transitioning()) {
        const bool selecting = after_stones_ == Page::starting;
        switch (stones_.advance(!selecting || page_ == Page::game)) {
        case StoneTransition::Event::impact:
            apply_destination();
            sound_commands_.push_back(StoneTransition::crash); // impact on a separate effects track
            break;
        case StoneTransition::Event::opening:
            sound_commands_.push_back(StoneTransition::whoosh);
            break;
        case StoneTransition::Event::none: break;
        }
        dirty_ = true;
        if (!selecting) return error_.empty();
        std::copy_n(in.player, 2, held_);
    }
    if (page_ == Page::coop_difficulty) {
        if (edge & (BTN_UP | BTN_DOWN)) focus(1 - row_);
        const int direction = int(bool(edge & BTN_RIGHT)) - int(bool(edge & BTN_LEFT));
        int &value = row_ == 0 ? values_[0] : coop_teammates_;
        const int next = std::clamp(value + direction, row_ == 0 ? 1 : 0, row_ == 0 ? settings_rows[0].maximum : 1);
        if (next != value) {
            value = next;
            sound_commands_.push_back(kCursor);
            dirty_ = true;
        }
        if (edge & (BTN_START | BTN_PUNCH)) {
            if (!cmos_set_adjust(core_, settings_rows[0].id, values_[0], error_)) return false;
            game::coop_cpu_teammate = coop_teammates_ != 0;
            std::copy_n(in.player, 2, held_);
            previous_ = host_keys | in.player[1];
            sound_commands_.push_back(kPick);
            page_ = Page::game;
        }
        return true;
    }
    if (capturing_ || wait_release_) {
        if (!keys) wait_release_ = false;
        return true;
    }
    const bool toggle_pause = (edge & BTN_PAUSE) && (paused() || can_pause());
    if (paused() || toggle_pause)
        std::copy_n(in.player, 2, held_);
    if (toggle_pause) {
        if (paused()) back();
        else {
            page_ = Page::pause;
            row_ = 0;
            glow_tick_ = 0;
            sound_commands_ = {0};
            dirty_ = true;
        }
        return true;
    }
    if (page_ == Page::game) {
        for (int p = 0; p < 2; ++p) {
            held_[p] &= in.player[p];
            in.player[p] &= ~held_[p];
        }
        if (!core_.step(in)) return false;
        const auto state = core_.game_state();
        if (state == eq::game::INAMODE || state == eq::game::INGAMEOVER ||
            (coop_session_ && state == eq::game::INWAITCONT)) {
            if (coop_session_) {
                if (!core_.restart() || !wait_for_attract()) return false;
                start_coop();
            } else change_with_stones(Page::main);
        } else if (awaiting_coop_difficulty_ && state == eq::game::INPREGAME) {
            awaiting_coop_difficulty_ = false;
            page_ = Page::coop_difficulty;
            row_ = 0;
            previous_ = host_keys;
            dirty_ = true;
        }
        return true;
    }
    if (page_ != Page::starting) {
        glow_tick_ = (glow_tick_ + 1) % (kGlowPhases * kTicksPerPhase);
        if (glow_tick_ % kTicksPerPhase == 0) dirty_ = true;
        const int count = item_count();
        if (page_ == Page::controls && (edge & (BTN_LEFT | BTN_RIGHT | BTN_UP | BTN_DOWN))) {
            controls_focus(edge);
        } else if (page_ == Page::settings && (edge & (BTN_UP | BTN_DOWN))) {
            const int last = count - 1;
            if (row_ == last) focus(section_);
            else {
                section_ = row_;
                const int next = row_ + (edge & BTN_UP ? -2 : 2);
                focus(next >= 0 && next < last ? next : last);
            }
        } else if (page_ == Page::main && (edge & (BTN_UP | BTN_DOWN))) {
            if (row_ == kMainQuit) focus(edge & BTN_UP ? kMainSettings + main_column_ : kMainPlay + main_column_);
            else {
                main_column_ = row_ % 2;
                const int next = row_ + (edge & BTN_UP ? -2 : 2);
                focus(next >= 0 && next < kMainQuit ? next : kMainQuit);
            }
        } else if (page_ == Page::display && (edge & (BTN_UP | BTN_DOWN))) {
            // The value rows scroll; APPLY and BACK are fixed buttons and never scrolled away.
            const int next = (row_ + (edge & BTN_UP ? kDisplayRows - 1 : 1)) % kDisplayRows;
            focus(next);
            if (next < kDisplayRows - 2) display_top_ = std::clamp(next - 1, 0, kDisplayRows - 2 - 4);
        } else if (page_ == Page::display && (edge & (BTN_LEFT | BTN_RIGHT)) && row_ < kDisplayRows - 2) {
            change(edge & BTN_LEFT ? -1 : 1);
        } else if (edge & (BTN_UP | BTN_DOWN)) {
            focus((row_ + (edge & BTN_UP ? count - 1 : 1)) % count);
        } else if (edge & (BTN_LEFT | BTN_RIGHT)) {
            if ((page_ == Page::settings || page_ == Page::main) && row_ < count - 1) {
                const int neighbor = row_ + (edge & BTN_LEFT ? -1 : 1);
                if (neighbor >= 0 && neighbor < count - 1 && neighbor / 2 == row_ / 2) focus(neighbor);
            } else if (details() && row_ < count - 1) change(edge & BTN_LEFT ? -1 : 1);
        } else if (edge & (BTN_START | BTN_PUNCH)) activate();
        else if (edge & BTN_BLOCK) back();
    }
    if (page_ == Page::starting) {
        ArcadeInput start;
        if (start_ticks_++ % 12 < 5) {
            const auto joined = core_.peek32(core_.symbol("PSTATUS")) & 3u;
            for (int p = 0; p < 2; ++p)
                if ((start_players_ & ~joined) & (1u << p)) start.player[p] = BTN_START;
        }
        if (!core_.step(start)) return false;
        if (core_.game_state() == eq::game::INSELECT &&
            (core_.peek32(core_.symbol("PSTATUS")) & start_players_) == start_players_) {
            page_ = Page::game;
            std::copy_n(in.player, 2, held_);
        } else if (start_ticks_ > 120) {
            error_ = "The game could not start wrestler selection";
        }
    }
    return error_.empty();
}

void FrontMenu::section_title(int index, int x, int y, bool gold)
{
    const Section &section = sections_[index];
    if (section.label >= 0) label(section.label, x, y, gold, true);
    else text(section.name, x, y, gold);
}

// The Display page. Outside a window (headless) it shows the defaults and applies nothing.
void FrontMenu::enter_display_page()
{
    display_candidate_ = display_ ? display_->display() : DisplayConfig{};
    confirm_pending_ = false;
    confirm_deadline_ = 0;
    display_top_ = 0;
    display_message_.clear();
}

// The boxes the page draws into and the mouse hits: one calculation for both, applied by the fixed buttons of the
// Display page and by the shared confirmation dialog.
FrontMenu::Box FrontMenu::display_button(int index) const
{
    constexpr int y = 188, w = 168, h = 40;
    return {index == 0 ? 27 : 205, y, w, h};  // APPLY, BACK: below the scrolling list, always visible
}

FrontMenu::Box FrontMenu::confirm_button(int index) const
{
    return {100, index == 0 ? 112 : 160, 200, 40};  // KEEP CHANGES, REVERT
}

int FrontMenu::text_width(const std::string &line) const
{
    auto glyph = [](char c) { return c >= 'A' && c <= 'Z' ? GlyphA + c-'A' :
                                     c >= '0' && c <= '9' ? GlyphA + 26+c-'0' : -1; };
    int width = 0;
    for (char c : line) width += glyph(c) < 0 ? 5 : labels_[glyph(c)].width + 1;
    return width;
}

FrontMenu::ValueRowLayout FrontMenu::value_row_layout(int row, int value) const
{
    const char *choice = display_choice(row, value);
    return value_row_layout(text_width(choice), value > 0, value < display_choices(row) - 1);
}

FrontMenu::ValueRowLayout FrontMenu::value_row_layout(int value_width, bool left, bool right) const
{
    const int half = std::max(62, value_width / 2 + 16);  // outside the value text, never on top of it
    return {kValue - half, kValue + half, left, right};
}

int FrontMenu::display_resolution_count() const
{
    if (!display_) return 1;
    if (display_candidate_.mode == WindowMode::Windowed) return static_cast<int>(Renderer::window_sizes(display_candidate_.monitor).size());
    if (display_candidate_.mode == WindowMode::Fullscreen) return static_cast<int>(Renderer::display_modes(display_candidate_.monitor).size());
    return 1;
}

int FrontMenu::display_refresh_count() const
{
    if (!display_ || display_candidate_.mode != WindowMode::Fullscreen) return 1;
    const auto modes = Renderer::display_modes(display_candidate_.monitor);
    if (display_candidate_.fullscreen_width == 0) return 1;
    int count = 0;
    for (const auto &m : modes)
        if (m.width == display_candidate_.fullscreen_width && m.height == display_candidate_.fullscreen_height) ++count;
    return std::max(1, count);
}

int FrontMenu::display_choices(int row) const
{
    switch (row) {
    case 0: return 3;                          // windowed / borderless / fullscreen
    case 1: return display_ ? Renderer::display_count() : 1;
    case 2: return display_resolution_count();
    case 3: return display_refresh_count();
    case 4: return 2;                          // widescreen / classic
    case 5: return 2;                          // 4:3 / square
    case 6: return 3;                          // sharp / pixel / smooth
    case 7: return 2;                          // scanlines
    default: return 1;                         // apply, back
    }
}

const char *FrontMenu::display_name(int row) const
{
    static const char *const names[kDisplayRows] = {"DISPLAY MODE", "MONITOR", "RESOLUTION", "REFRESH RATE",
                                                    "FRAME", "ASPECT RATIO", "SCALING", "SCANLINES", "APPLY", "BACK"};
    return names[row];
}

const char *FrontMenu::display_choice(int row, int value) const
{
    char *out = display_value_text_;
    switch (row) {
    case 0: return value == 0 ? "WINDOWED" : value == 1 ? "BORDERLESS" : "FULLSCREEN";
    case 1: {
        const std::string name = display_ ? Renderer::display_name(value) : "DISPLAY 1";
        std::snprintf(out, sizeof display_value_text_, "%s", name.c_str());
        return out;
    }
    case 2: {
        if (!display_) return "1280X720";
        if (display_candidate_.mode == WindowMode::Windowed) {
            const auto sizes = Renderer::window_sizes(display_candidate_.monitor);
            const auto &s = sizes[std::min<size_t>(value, sizes.size() - 1)];
            std::snprintf(out, sizeof display_value_text_, "%dX%d", s.first, s.second);
        } else if (display_candidate_.mode == WindowMode::Fullscreen) {
            const auto modes = Renderer::display_modes(display_candidate_.monitor);
            if (modes.empty()) return "NONE";
            const auto &m = modes[std::min<size_t>(value, modes.size() - 1)];
            std::snprintf(out, sizeof display_value_text_, "%dX%d", m.width, m.height);
        } else {
            return "DESKTOP";
        }
        return out;
    }
    case 3: {
        if (!display_ || display_candidate_.mode != WindowMode::Fullscreen) return " ";
        int seen = 0, index = 0, refresh = 0;
        for (const auto &m : Renderer::display_modes(display_candidate_.monitor)) {
            if (m.width != display_candidate_.fullscreen_width || m.height != display_candidate_.fullscreen_height) continue;
            if (seen == value) { refresh = m.refresh; break; }
            ++seen;
        }
        (void)index;
        std::snprintf(out, sizeof display_value_text_, "%d HZ", refresh);
        return out;
    }
    case 4: return value == 0 ? "WIDESCREEN 16:9" : "CLASSIC 4:3";
    case 5: return value == 0 ? "4:3" : "SQUARE";
    case 6: return value == 0 ? "SHARP" : value == 1 ? "PIXEL" : "SMOOTH";
    case 7: return value ? "ON" : "OFF";
    default: return "";
    }
}

int FrontMenu::display_value(int row) const
{
    const auto &c = display_candidate_;
    switch (row) {
    case 0: return c.mode == WindowMode::Fullscreen ? 2 : c.mode == WindowMode::Borderless ? 1 : 0;
    case 1: return c.monitor;
    case 2: {
        if (!display_) return 0;
        if (c.mode == WindowMode::Windowed) {
            const auto sizes = Renderer::window_sizes(c.monitor);
            for (size_t i = 0; i < sizes.size(); ++i)
                if (sizes[i].first == c.window_width && sizes[i].second == c.window_height) return static_cast<int>(i);
            return 0;
        }
        if (c.mode == WindowMode::Fullscreen) {
            const auto modes = Renderer::display_modes(c.monitor);
            for (size_t i = 0; i < modes.size(); ++i)
                if (modes[i].width == c.fullscreen_width && modes[i].height == c.fullscreen_height) return static_cast<int>(i);
            return 0;
        }
        return 0;
    }
    case 3: {
        if (!display_ || c.mode != WindowMode::Fullscreen) return 0;
        int seen = 0;
        for (const auto &m : Renderer::display_modes(c.monitor)) {
            if (m.width != c.fullscreen_width || m.height != c.fullscreen_height) continue;
            if (m.refresh == c.fullscreen_refresh) return seen;
            ++seen;
        }
        return 0;
    }
    case 4: return display_ && display_->frame_view() == FrameView::Wide ? 0 : 1;
    case 5: return display_ && display_->square_pixels() ? 1 : 0;
    case 6: return !display_ ? 0 : display_->filter() == ScaleFilter::Sharp ? 0 : display_->filter() == ScaleFilter::Pixel ? 1 : 2;
    case 7: return display_ && display_->scanlines() ? 1 : 0;
    default: return 0;
    }
}

void FrontMenu::change_display(int row, int delta)
{
    if (!display_) return;
    DisplayConfig c = display_candidate_;
    const int choices = display_choices(row), value = std::clamp(display_value(row) + delta, 0, choices - 1);
    if (value == display_value(row)) return;
    switch (row) {
    case 0: c.mode = value == 0 ? WindowMode::Windowed : value == 1 ? WindowMode::Borderless : WindowMode::Fullscreen;
        if (c.mode == WindowMode::Fullscreen) {
            const auto modes = Renderer::display_modes(c.monitor);
            if (!modes.empty() && !c.fullscreen_width) {
                c.fullscreen_width = modes.front().width;
                c.fullscreen_height = modes.front().height;
                c.fullscreen_refresh = modes.front().refresh;
            }
        }
        break;
    case 1: c.monitor = value; break;
    case 2:
        if (c.mode == WindowMode::Windowed) {
            const auto sizes = Renderer::window_sizes(c.monitor);
            c.window_width = sizes[std::min<size_t>(value, sizes.size() - 1)].first;
            c.window_height = sizes[std::min<size_t>(value, sizes.size() - 1)].second;
        } else if (c.mode == WindowMode::Fullscreen) {
            const auto modes = Renderer::display_modes(c.monitor);
            if (!modes.empty()) {
                const auto &m = modes[std::min<size_t>(value, modes.size() - 1)];
                c.fullscreen_width = m.width;
                c.fullscreen_height = m.height;
                c.fullscreen_refresh = m.refresh;
            }
        }
        break;
    case 3: {
        const auto modes = Renderer::display_modes(c.monitor);
        int seen = 0;
        for (const auto &m : modes) {
            if (m.width != c.fullscreen_width || m.height != c.fullscreen_height) continue;
            if (seen == value) { c.fullscreen_refresh = m.refresh; break; }
            ++seen;
        }
        break;
    }
    case 4: display_->set_frame_view(value == 0 ? FrameView::Wide : FrameView::Classic);
        sound_commands_.push_back(kCursor); dirty_ = true; return;
    case 5: display_->set_square_pixels(value != 0); sound_commands_.push_back(kCursor); dirty_ = true; return;
    case 6: display_->set_filter(value == 0 ? ScaleFilter::Sharp : value == 1 ? ScaleFilter::Pixel : ScaleFilter::Smooth);
        sound_commands_.push_back(kCursor); dirty_ = true; return;
    case 7: display_->set_scanlines(value != 0); sound_commands_.push_back(kCursor); dirty_ = true; return;
    default: return;
    }
    // A new mode or monitor may no longer offer the edited size or the chosen fullscreen mode: normalise the draft to
    // a value the display does offer, so the page and the trial agree on what is selected.
    if (!display_) return;
    if (c.monitor < 0 || c.monitor >= Renderer::display_count()) c.monitor = 0;
    if (c.mode == WindowMode::Windowed) {
        const auto sizes = Renderer::window_sizes(c.monitor);
        if (!std::any_of(sizes.begin(), sizes.end(), [&](const std::pair<int, int> &s) {
                return s.first == c.window_width && s.second == c.window_height;
            })) {
            c.window_width = sizes.front().first;
            c.window_height = sizes.front().second;
        }
    } else if (c.mode == WindowMode::Fullscreen) {
        const auto modes = Renderer::display_modes(c.monitor);
        const bool offered = std::any_of(modes.begin(), modes.end(), [&](const DisplayModeInfo &m) {
            return m.width == c.fullscreen_width && m.height == c.fullscreen_height &&
                   (c.fullscreen_refresh == 0 || m.refresh == c.fullscreen_refresh);
        });
        if (!offered && !modes.empty()) {
            c.fullscreen_width = modes.front().width;
            c.fullscreen_height = modes.front().height;
            c.fullscreen_refresh = modes.front().refresh;
        }
    }
    display_candidate_ = c;
    sound_commands_.push_back(kCursor);
    dirty_ = true;
}

void FrontMenu::apply_display_page()
{
    if (!display_ || confirm_pending_ || !display_dirty()) return;  // Apply is disabled until the draft changes
    std::string error;
    if (!display_->apply_display(display_candidate_, error)) {
        // The renderer restored the previous mode; say why on the page instead of doing nothing.
        display_message_ = error.empty() ? "THE DISPLAY MODE COULD NOT BE SET" : error;
        dirty_ = true;
        return;
    }
    display_message_.clear();
    start_confirm(display_->display_deadline());
}

void FrontMenu::start_confirm(uint64_t deadline)
{
    confirm_pending_ = true;
    confirm_deadline_ = deadline;
    confirm_index_ = 0;
    sound_commands_.push_back(kPick);
    dirty_ = true;
}

bool FrontMenu::display_dirty() const
{
    if (!display_) return false;
    const DisplayConfig &c = display_candidate_, &d = display_->display();
    return c.mode != d.mode || c.monitor != d.monitor ||
           c.window_width != d.window_width || c.window_height != d.window_height ||
           c.fullscreen_width != d.fullscreen_width || c.fullscreen_height != d.fullscreen_height ||
           c.fullscreen_refresh != d.fullscreen_refresh;
}

void FrontMenu::finish_confirm()
{
    confirm_pending_ = false;
    if (display_) display_candidate_ = display_->display();
    dirty_ = true;
}

void FrontMenu::keep_display_page()
{
    if (!display_) return;
    display_->keep_display();
    finish_confirm();
    row_ = kDisplayRows - 1;  // BACK
    sound_commands_.push_back(kPick);
}

void FrontMenu::revert_display_page()
{
    if (!display_ || !confirm_pending_) return;
    display_->revert_display();
    finish_confirm();
    row_ = kDisplayRows - 2;  // APPLY
    sound_commands_.push_back(kCursor);
}

int FrontMenu::confirm_hit(int x, int y) const
{
    for (int i = 0; i < 2; ++i) {
        const Box box = confirm_button(i);
        if (x >= box.x && x < box.x + box.w && y >= box.y && y < box.y + box.h) return i;
    }
    return -1;
}

// The shared confirmation: the page's Apply and F11 both show this dialog over whatever picture is up (a menu page
// or the match), with the same two buttons and the one real-time countdown.
void FrontMenu::draw_confirm_dialog()
{
    const long left = static_cast<long>(confirm_deadline_ - std::min(confirm_deadline_, SDL_GetTicks64() + 999)) / 1000;
    // The panel and the buttons: the same boxes the mouse and the focus use (confirm_button).
    const Box panel{76, 62, 248, 160};
    for (int y = std::max(0, panel.y); y < std::min(kScreenH, panel.y + panel.h); ++y)
        std::fill_n(&target()[y * kScreenW + std::max(0, panel.x)], std::min(kScreenW, panel.x + panel.w) -
                    std::max(0, panel.x), 0xff14141eu);
    text("KEEP THESE SETTINGS?", 200, 78, true);
    for (int i = 0; i < 2; ++i)
        draw_action_button(confirm_button(i), i == 0 ? "KEEP CHANGES" : "REVERT", i == confirm_index_);
    std::snprintf(display_value_text_, sizeof display_value_text_, "REVERT IN %ld", left);
    text(display_value_text_, 200, 210, false);
}

void FrontMenu::draw_action_button(const Box &box, const char *label_text, bool selected)
{
    const int phase = selected ? 1 + glow_tick_ / kTicksPerPhase : 0;
    const int middle = box.y + box.h / 2, center = box.x + box.w / 2;
    sprite(plates_[0][phase], center - button_size(109, true), middle - button_size(48, true), true);
    text(label_text, center, middle, selected);
}

void FrontMenu::draw_value_row(int row, const Box &box, bool selected)
{
    const int middle = box.y + box.h / 2;
    const int value = display_value(row);
    if (selected) sprite(right_, box.x, middle - right_.height / 2);
    text(display_name(row), 51, middle, selected, false);
    const ValueRowLayout layout = value_row_layout(row, value);
    if (layout.left) sprite(left_, layout.left_x - left_.width / 2, middle - left_.height / 2);
    text(display_choice(row, value), kValue, middle, selected);
    if (layout.right) sprite(right_, layout.right_x - right_.width / 2, middle - right_.height / 2);
}

void FrontMenu::label(int index, int anchor_x, int middle_y, bool gold, bool centered)
{
    const Label &sprite = labels_[index];
    int x = centered ? anchor_x - sprite.width / 2 : anchor_x;
    int y = middle_y - sprite.height / 2;
    for (int j = 0; j < sprite.height; ++j) {
        for (int i = 0; i < sprite.width; ++i) {
            uint32_t pixel = sprite.colors[gold][j * sprite.width + i];
            if (pixel) target()[(y + j) * kScreenW + x + i] = pixel;
        }
    }
}

void FrontMenu::text(const std::string &line, int anchor, int y, bool gold, bool centered)
{
    auto glyph = [](char c) { return c >= 'A' && c <= 'Z' ? GlyphA + c-'A' :
                                     c >= '0' && c <= '9' ? GlyphA + 26+c-'0' : -1; };
    int width = 0;
    for (char c : line) width += glyph(c) < 0 ? 5 : labels_[glyph(c)].width + 1;
    int x = centered ? anchor - width / 2 : anchor;
    for (char c : line) {
        const int id = glyph(c);
        if (id >= 0) { label(id, x, y, gold, false); x += labels_[id].width + 1; }
        else {
            if ((c == '.' || c == ':') && x >= 0 && x+2 < kScreenW) {
                for (int dy : {2,3}) {
                    std::fill_n(&target()[(y+dy)*kScreenW+x], 2, 0xffffda68);
                    if (c == ':') std::fill_n(&target()[(y+dy-5)*kScreenW+x], 2, 0xffffda68);
                }
            }
            x += 5;
        }
    }
}

void FrontMenu::draw_controls()
{
    label(Controls, 200, 15, true, true);
    const int count = item_count();
    for (int i = 0; i < count; ++i) {
        const Box box = item_box(i);
        const int y = box.y + box.h / 2;
        const bool selected = row_ == i;
        if (selected) sprite(right_, box.x, y - right_.height / 2);
        if (i < 2 || i >= count - 2) {
            const std::string device = controls_pad_ ? " GAMEPAD" : " KEYBOARD";
            const std::string title = i == 0 ? (controls_player_ ? "P2" : "P1") + device :
                i == 1 ? (attacks_ ? "ATTACKS" : "MOVEMENT") :
                i == count - 1 ? "BACK" : (confirm_reset_ ? "CONFIRM RESET" : "RESET ALL");
            text(title, box.x + box.w / 2, y, selected);
        } else {
            const auto action = static_cast<KeyboardBindings::Action>(
                (attacks_ ? KeyboardBindings::Punch : KeyboardBindings::Up) + i - 2);
            text(KeyboardBindings::action_name(action), 54, y, selected, false);
            std::string bound;
            if (selected && capturing_) bound = controls_pad_ ? "PRESS BUTTON" : "PRESS KEY";
            else if (controls_pad_ && KeyboardBindings::pad_fixed(action)) bound = "D PAD";
            else if (controls_pad_) {
                const int family = pads_ ? pads_->family(controls_player_) : PadXbox;
                bound = KeyboardBindings::pad_name(bindings_.pad(controls_player_, action), family);
            } else {
                const int scan = bindings_.key(controls_player_, action);
                bound = scan ? KeyboardBindings::key_name(scan) : "NONE";
            }
            text(bound, 292, y, selected);
        }
    }
    const bool pad_here = pads_ && pads_->connected(controls_player_);
    const char *hint = capturing_ ? (controls_pad_ ? "BACK TO CANCEL" : "ESC TO CANCEL")
        : row_ == 0 ? "SELECT TO SWITCH PLAYER OR DEVICE"
        : row_ == 1 ? "SELECT TO SWITCH GROUP" : row_ == count - 2 ? "BOTH PLAYERS AND DEVICES"
        : row_ == count - 1 ? "" : !controls_pad_ ? "SELECT TO CHANGE KEY"
        : pad_here ? "SELECT TO CHANGE BUTTON" : "NO GAMEPAD CONNECTED";
    text(controls_message_.empty() ? hint : controls_message_, 200, 242, false);
}

void FrontMenu::draw()
{
    if (paused()) {
        const auto frame = core_.frame_argb();
        pixels_.resize(kScreenW * kScreenH);
        std::transform(frame, frame + pixels_.size(), pixels_.begin(),
                       [](uint32_t pixel) { return 0xff000000u | ((pixel & 0x00fefefeu) >> 1); });
    } else pixels_ = background_;
    target_ = pixels_.data();
    draw_layer();
    target_ = nullptr;
    dirty_ = false;
}

// The page's own drawing, without its background: the classic picture puts it over the menu's background (or the
// dimmed game frame); the wide picture puts it over the background continued to the wide edges.
void FrontMenu::draw_layer()
{
    // Over a game frame only the confirmation dialog has something to draw (the frame itself is the picture).
    if (!visible()) {
        if (confirm_pending_) draw_confirm_dialog();
        return;
    }
    if (page_ == Page::coop_difficulty) {
        sprite(title_, (kScreenW - title_.width) / 2, 1);
        for (int i = 0; i < 2; ++i) {
            const int y = 89 + i * 41;
            const bool selected = row_ == i;
            const int value = i == 0 ? values_[0] : coop_teammates_;
            if (selected) sprite(right_, 22, y - right_.height / 2);
            text(i == 0 ? "CPU DIFFICULTY" : "CPU TEAMMATES", 51, y, selected, false);
            if (value > (i == 0 ? 1 : 0)) sprite(left_, 249, y - left_.height / 2);
            text(std::to_string(value), 298, y, selected);
            if (value < (i == 0 ? settings_rows[0].maximum : 1)) sprite(right_, 334, y - right_.height / 2);
        }
        text(coop_teammates_ ? "3 VS 3" : "2 VS 2", 200, 171, true);
        text("HOST PRESS START OR PUNCH", 200, 208, false);
        return;
    }
    if (page_ == Page::controls) {
        draw_controls();
        return;
    }
    const int count = item_count();
    for (int i = 0; i < count; ++i) {
        const Box box = item_box(i);
        if (!box.w) continue;
        const int center = box.x + box.w / 2, middle = box.y + box.h / 2;
        const bool selected = i == row_;
        if (page_ == Page::display && i < kDisplayRows - 2) {
            draw_value_row(i, box, selected);
        } else if (page_ == Page::display && i == kDisplayRows - 2) {
            draw_action_button(box, "APPLY", selected && display_dirty());  // disabled until the draft changes
        } else if (page_ == Page::display) {
            draw_action_button(box, "BACK", selected);
        } else if (details() && i != count - 1) {
            const bool audio = page_ == Page::audio;
            const int value = audio ? audio_levels_[i] : values_[i];
            if (selected) sprite(right_, box.x, middle - right_.height / 2);
            label((audio ? MasterVolume : Difficulty) + i, 51, middle, selected, false);
            const int value_label = audio ? PercentZero + value : One - 1 + value;
            const ValueRowLayout layout = value_row_layout(labels_[value_label].width, value > (audio ? 0 : 1),
                                                          value < (audio ? 10 : settings_rows[i].maximum));
            if (layout.left) sprite(left_, layout.left_x - left_.width / 2, middle - left_.height / 2);
            label(value_label, kValue, middle, selected, true);
            if (layout.right) sprite(right_, layout.right_x - right_.width / 2, middle - right_.height / 2);
            if (audio) {
                // Ten segments use the same gold and dark stone tones as the lettering and plates.
                for (int n = 0; n < 10; ++n)
                    for (int y = middle + 11; y < middle + 14; ++y)
                        std::fill_n(&target()[y * kScreenW + kValue - 35 + n * 7], 5,
                                    n < value ? 0xffffcd36u : 0xff393944u);
            }
        } else {
            const int phase = selected ? 1 + glow_tick_ / kTicksPerPhase : 0;
            const bool compact = settings() || page_ == Page::main;
            sprite(plates_[i & 1][phase], center - button_size(109, compact),
                   middle - button_size(48, compact), compact);
            if (settings() && i != count - 1) {
                section_title(i, center, middle, selected);
            } else {
                static constexpr int main_labels[kMainItems] = {Play, Training, Settings, PrivateCoop, Quit};
                const int text = paused() ? Resume + i : settings() ? Back
                               : i == kMainQuit && confirm_quit_ ? ConfirmQuit : main_labels[i];
                label(text, center, middle, selected, true);
            }
        }
    }
    if (paused()) label(Paused, 200, 21, true, true);
    else if (settings()) {
        if (details()) section_title(section_, 200, 24, false);
        else label(Settings, 200, 24, false, true);
    } else if (page_ == Page::main) sprite(title_, (kScreenW - title_.width) / 2, 1);
    if (page_ == Page::display && !display_message_.empty()) text(display_message_, 200, 236, true);
    if (confirm_pending_) draw_confirm_dialog();
}

const uint32_t *FrontMenu::picture()
{
    if (!visible() && !transitioning() && !confirm_pending_) return core_.frame_argb();
    if (dirty_ || !visible() || confirm_pending_) {
        if (transitioning() && after_stones_ == Page::starting && stones_.closing()) pixels_ = departure_;
        else if (page_ == Page::game || page_ == Page::starting) {
            const auto *frame = core_.frame_argb();
            pixels_.assign(frame, frame + kScreenW * kScreenH);
            if (confirm_pending_) {  // the shared confirmation dialog over the match's picture
                target_ = pixels_.data();
                draw_layer();
                target_ = nullptr;
            }
        } else draw();
        if (transitioning()) stones_.draw(pixels_.data(), stone_image_.data(), kScreenW, stone_area_);
        dirty_ = false;
    }
    return pixels_.data();
}

const uint32_t *FrontMenu::picture_wide()
{
    if (!visible() && !transitioning() && !confirm_pending_) return core_.frame_argb_wide();
    // A game frame with the confirmation dialog: without a wide game picture there is nothing to put the dialog on.
    if (!visible() && confirm_pending_ && !core_.frame_argb_wide()) return nullptr;
    if (!wide_frame()) return nullptr;
    compose_wide();
    return wide_pixels_.data();
}

bool FrontMenu::wide_frame() const
{
    return !display_ || display_->frame_view() == FrameView::Wide;
}

// The wide picture of the menu's page: the background continued to the wide edges (or the wide game frame dimmed for
// the pause page), the page's own drawing at its classic size and place, and the stone doors stretched to the edges.
void FrontMenu::compose_wide()
{
    wide_pixels_.assign(static_cast<size_t>(video::kWideW) * kScreenH, 0);
    if (transitioning() && after_stones_ == Page::starting && stones_.closing() && !wide_departure_.empty())
        wide_pixels_ = wide_departure_;
    else if (paused()) {
        const uint32_t *frame = core_.frame_argb_wide();
        if (frame)
            for (size_t i = 0; i < wide_pixels_.size(); ++i)
                wide_pixels_[i] = 0xff000000u | ((frame[i] & 0x00fefefeu) >> 1);
        else if (!pixels_.empty())
            stretch_background(wide_pixels_.data(), pixels_.data());
    } else if (!visible()) {
        // A game frame with the shared confirmation dialog over it: the wide game picture, then the dialog layer.
        const uint32_t *frame = core_.frame_argb_wide();
        if (frame) std::copy(frame, frame + wide_pixels_.size(), wide_pixels_.begin());
    } else if (!background_.empty())
        stretch_background(wide_pixels_.data(), background_.data());
    ui_layer_.assign(static_cast<size_t>(kScreenW) * kScreenH, 0);
    target_ = ui_layer_.data();
    draw_layer();
    target_ = nullptr;
    for (int y = 0; y < kScreenH; ++y)
        for (int x = 0; x < kScreenW; ++x) {
            const uint32_t pixel = ui_layer_[static_cast<size_t>(y) * kScreenW + x];
            if (pixel) wide_pixels_[static_cast<size_t>(y) * video::kWideW + x + video::kWideLeft] = pixel;
        }
    if (!stones_.active() || stone_image_.empty()) return;
    stones_.draw(wide_pixels_.data(), stone_image_.data(), video::kWideW, stone_area_);
}

// The classic picture's background continued to the wide edges (the stone texture widens; nothing is mirrored and no
// flat colour is put at the sides): a source row spreads over a whole wide row.
void FrontMenu::stretch_background(uint32_t *dest, const uint32_t *src) const
{
    for (int y = 0; y < kScreenH; ++y) {
        const uint32_t *row = src + static_cast<size_t>(y) * kScreenW;
        uint32_t *out = dest + static_cast<size_t>(y) * video::kWideW;
        for (int x = 0; x < video::kWideW; ++x) out[x] = row[x * kScreenW / video::kWideW];
    }
}

const uint32_t *FrontMenu::lobby_picture(const std::string &status, const std::string &invite,
                                         const std::vector<std::string> &actions, int selected)
{
    pixels_ = background_;
    target_ = pixels_.data();
    draw_lobby_layer(status, invite, actions, selected);
    target_ = nullptr;
    dirty_ = true;
    return pixels_.data();
}

const uint32_t *FrontMenu::lobby_picture_wide(const std::string &status, const std::string &invite,
                                              const std::vector<std::string> &actions, int selected)
{
    wide_pixels_.assign(static_cast<size_t>(video::kWideW) * kScreenH, 0);
    if (!background_.empty()) stretch_background(wide_pixels_.data(), background_.data());
    ui_layer_.assign(static_cast<size_t>(kScreenW) * kScreenH, 0);
    target_ = ui_layer_.data();
    draw_lobby_layer(status, invite, actions, selected);
    target_ = nullptr;
    for (int y = 0; y < kScreenH; ++y)
        for (int x = 0; x < kScreenW; ++x) {
            const uint32_t pixel = ui_layer_[static_cast<size_t>(y) * kScreenW + x];
            if (pixel) wide_pixels_[static_cast<size_t>(y) * video::kWideW + x + video::kWideLeft] = pixel;
        }
    return wide_pixels_.data();
}

void FrontMenu::draw_lobby_layer(const std::string &status, const std::string &invite,
                                 const std::vector<std::string> &actions, int selected)
{
    sprite(title_, (kScreenW - title_.width) / 2, 1);
    text("PRIVATE COOP", 200, 83, true);
    text(status, 200, 111, false); text(invite, 200, 135, true);
    for (int i = 0; i < static_cast<int>(actions.size()); ++i) {
        const int y = 164+32*i;
        if (i == selected) sprite(right_, 75, y-right_.height/2);
        text(actions[i], 200, y, i == selected);
    }
}
} // namespace wwf

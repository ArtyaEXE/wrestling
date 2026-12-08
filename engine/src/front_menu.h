#pragma once

#include "core.h"
#include "stone_transition.h"
#include "display_config.h"
#include <array>
#include <cstdint>
#include <iosfwd>

namespace wwf {

class Renderer;

class FrontMenu {
public:
    explicit FrontMenu(Core &core) : core_(core) {}
    bool open(const std::string &gen_dir, const std::string &cmos_path);
    bool step(ArcadeInput input);
    const uint32_t *picture();
    // The wide picture of the same scene (video/screen.h kWideW x kWideH): the classic canvas' drawing composed onto
    // the wide frame (its background continued to the edges, the page's own drawing kept at its classic size and
    // place, the stone doors stretched to the edges). Null when the picture is not available (a game frame without a
    // display list), the caller then presents picture().
    const uint32_t *picture_wide();
    // Whether the player's Display setting asks for the wide picture (or there is no window: the tests' headless runs).
    bool wide_frame() const;
    bool visible() const { return page_ != Page::game; }
    bool paused() const { return page_ == Page::pause; }
    bool preparing_selection() const { return page_ == Page::starting; }
    bool at_coop_difficulty() const { return page_ == Page::coop_difficulty; }
    bool wants_coop() const { return wants_coop_; }
    bool wants_quit() const { return wants_quit_; }  // QUIT confirmed in the main menu
    bool at_main() const { return page_ == Page::main; }
    void start_coop() { coop_session_ = true; sound_commands_ = {0}; start_selection(3); }
    const uint32_t *lobby_picture(const std::string &status, const std::string &invite,
                                  const std::vector<std::string> &actions, int selected);
    // The same lobby screen as the wide picture (the background continued to the edges, the text at its classic size).
    const uint32_t *lobby_picture_wide(const std::string &status, const std::string &invite,
                                       const std::vector<std::string> &actions, int selected);
    bool can_pause() const;
    bool transitioning() const { return stones_.active(); }
    bool doors_closed() const { return stones_.covered(); }
    const std::vector<uint32_t> &door_art() const { return stone_image_; }
    bool settings() const { return page_ == Page::settings || page_ == Page::controls || details(); }
    // The window's picture choices (the Display page); null without a window: the page shows the defaults.
    void set_display(Renderer *display) { display_ = display; }
    void display_changed() { dirty_ = true; }  // changed by a key (F5, F9, F10, F11): redraw
    bool display_editing() const { return page_ == Page::display; }
    // The shared display trial (Display -> Apply and F11): one dialog with Keep Changes / Revert and the 15 s timer.
    bool display_confirmation_pending() const { return confirm_pending_; }
    void display_trial_started(uint64_t deadline, bool use_game_controls)
    {
        start_confirm(deadline);
        confirm_uses_game_controls_ = use_game_controls;
    }
    void display_trial_finished() { if (confirm_pending_) finish_confirm(); }
    const std::array<int, 3> &audio_levels() const { return audio_levels_; }
    void change_master(int delta);
    const KeyboardBindings &bindings() const { return bindings_; }
    bool capture_key(int scan);
    bool capture_pad(int input);  // a pad button or trigger while the Controls page waits for one
    bool cancel_capture();        // the pad's Back while waiting
    // The connected pads (their families name the buttons on the Controls page); null without a window.
    void set_pads(Gamepads *pads) { pads_ = pads; }
    Gamepads *pads() const { return pads_; }
    void back();
    void hover(int x, int y);
    void click(int x, int y);
    void loaded_game();
    std::vector<int> take_sound_commands();
    const std::string &error() const { return error_.empty() ? core_.error() : error_; }

private:
    // The main menu's items: a grid like the settings' (two columns, QUIT alone below).
    enum MainItem { kMainPlay, kMainTraining, kMainSettings, kMainCoop, kMainQuit, kMainItems };
    enum class Page { main, settings, gameplay, audio, controls, display, starting, game, pause, coop_difficulty };
    // Packed in this order by tools/menu_art.py.
    enum LabelIndex { Play, Settings, Difficulty, MatchSpeed, Back, One, Gameplay = One + 10,
                      Audio, MasterVolume, Music, Effects, PercentZero, Paused = PercentZero + 11,
                      Resume, CharacterSelect, MainMenu, PrivateCoop, Controls, Display, Training, Quit,
                      ConfirmQuit, MoveList, GlyphA, LabelCount = GlyphA + 36 };
    // A section's title: its label in the menu art, or (label -1) text in the menu's letters.
    struct Section { Page page; int label; const char *name; };
    static constexpr Section sections_[] = {{Page::gameplay, Gameplay, nullptr}, {Page::audio, Audio, nullptr},
                                            {Page::controls, Controls, nullptr}, {Page::display, Display, nullptr}};
    bool details() const { return page_ == Page::gameplay || page_ == Page::audio || page_ == Page::display; }
    void section_title(int index, int x, int y, bool gold);
    struct Box { int x, y, w, h; };
    // the Display page: scaling, aspect, scanlines, full screen
    static constexpr int kDisplayRows = 10;  // 8 value rows, then APPLY and BACK (fixed buttons)
    int display_value(int row) const;
    int display_choices(int row) const;
    const char *display_name(int row) const;
    const char *display_choice(int row, int value) const;
    void change_display(int row, int delta);
    Renderer *display_ = nullptr;
    DisplayConfig display_candidate_;   // the page edits this; Apply makes it the trial
    // The shared confirmation dialog (Display -> Apply and F11): Keep Changes / Revert and one 15 s timer.
    bool confirm_pending_ = false;
    bool confirm_uses_game_controls_ = true;
    uint64_t confirm_deadline_ = 0;
    int confirm_index_ = 0;             // 0: KEEP CHANGES, 1: REVERT
    std::string display_message_;       // an SDL failure, explained on the page
    mutable char display_value_text_[64] = {};
    int display_top_ = 0;               // the first visible value row (the list scrolls, the buttons stay)
    void enter_display_page();
    void apply_display_page();
    void keep_display_page();
    void revert_display_page();
    std::vector<std::pair<int, int>> display_resolutions() const;
    std::vector<int> display_refresh_rates() const;
    // The one place every box comes from: drawing, the mouse hit test and the keyboard focus all read these.
    Box display_button(int index) const;   // 0: APPLY, 1: BACK
    Box confirm_button(int index) const;   // 0: KEEP CHANGES, 1: REVERT
    int text_width(const std::string &line) const;
    struct ValueRowLayout { int left_x, right_x; bool left, right; };
    ValueRowLayout value_row_layout(int row, int value) const;  // arrows outside the value text
    ValueRowLayout value_row_layout(int value_width, bool left, bool right) const;
    void draw_value_row(int row, const Box &box, bool selected);
    void draw_action_button(const Box &box, const char *text, bool selected);
    void draw_confirm_dialog();
    int confirm_hit(int x, int y) const;
    void start_confirm(uint64_t deadline);
    void finish_confirm();
    bool display_dirty() const;  // the draft differs from the confirmed display mode

    int item_count() const;
    Box item_box(int index) const;
    void change_audio(int index, int delta);
    int row_at(int x, int y) const;
    void activate();
    void change(int delta);
    void focus(int row);
    void enter_main();
    bool wait_for_attract();
    void start_selection(unsigned players);
    bool read_settings();
    void draw();
    void draw_layer();   // the page's own drawing onto target(), without its background
    void draw_controls();
    void draw_lobby_layer(const std::string &status, const std::string &invite,
                          const std::vector<std::string> &actions, int selected);
    void compose_wide();
    void stretch_background(uint32_t *dest, const uint32_t *src) const;
    uint32_t *target() { return target_ ? target_ : pixels_.data(); }
    void text(const std::string &line, int x, int y, bool gold, bool centered = true);
    void controls_focus(uint16_t edge);
    void activate_control();
    void save_bindings(const KeyboardBindings &updated);
    KeyboardBindings::Action selected_action() const;
    KeyboardBindings bindings_;
    std::string controls_path_, controls_message_;
    int controls_player_ = 0;
    bool controls_pad_ = false;  // the Controls page shows the player's gamepad (else the keyboard)
    Gamepads *pads_ = nullptr;
    bool attacks_ = false, capturing_ = false, wait_release_ = false, confirm_reset_ = false;
    void label(int index, int anchor_x, int middle_y, bool gold, bool centered);

    Core &core_;
    Page page_ = Page::game;
    Page after_stones_ = Page::main;
    StoneTransition stones_;
    std::vector<uint32_t> stone_image_;
    std::vector<uint32_t> departure_;
    StoneTransition::Rect stone_area_{0, 0, kScreenW, kScreenH};  // the controls tab switch covers its panel only
    void change_with_stones(Page target);
    void apply_destination();
    void play_selection(unsigned players);
    int section_ = 0, row_ = 0, start_ticks_ = 0;
    unsigned start_players_ = 1;
    unsigned glow_tick_ = 0;
    std::vector<int> sound_commands_;
    std::array<int, 2> values_{};
    std::array<int, 3> audio_levels_{7, 10, 10};  // master, music, effects in 10% steps
    std::string audio_path_;
    uint16_t previous_ = 0, held_[2]{};
    bool dirty_ = true;
    bool wants_coop_ = false;
    bool wants_quit_ = false, confirm_quit_ = false;
    int main_column_ = 0;  // the main grid's column to come back to from QUIT
    bool coop_session_ = false;
    bool awaiting_coop_difficulty_ = false;
    int coop_teammates_ = 0;
    std::string error_;
    std::vector<uint32_t> background_, pixels_;
    // The wide composition (picture_wide): the wide frame, the page's drawing as a layer of its own, the stone doors
    // as a layer (stretched to the wide edges) and the picture held while the doors close on the way into a match.
    std::vector<uint32_t> wide_pixels_, ui_layer_, wide_departure_;
    uint32_t *target_ = nullptr;  // where the drawing goes: pixels_ (the classic canvas) or the wide layer
    struct Label {
        int width = 0, height = 0;
        std::array<std::vector<uint32_t>, 2> colors;
    };
    std::array<Label, LabelCount> labels_;
    struct Sprite {
        int width = 0, height = 0;
        std::vector<uint32_t> pixels;
        bool read(std::istream &art);
    };
    void sprite(const Sprite &image, int x, int y, bool compact = false);
    Sprite title_, left_, right_;
    std::array<std::array<Sprite, 11>, 2> plates_;
};

} // namespace wwf

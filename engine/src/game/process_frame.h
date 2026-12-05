#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

namespace wwf::game {
enum class CrowdExit {
    pin_flash, score_shadow, combo_flash, second_wind, icon_glow, icon_sparkle, perfect, double_bonus,
    back_flash, start_sparkle, timeout_banner, disqual_banner, camera_flash, crowd_flash,
    jason, tony, vogel, prop, ladder_bit, wind_pause
};

struct CrowdContinuation {
    CrowdExit exit;
    std::optional<uint32_t> argument;
};

uint32_t legacy_crowd_return(CrowdExit exit);

enum class RoundSlideExit { top, bottom, icon_entered, icon_left };
struct RoundSlideContinuation {
    RoundSlideExit exit;
    uint32_t ticks;
};

uint32_t legacy_round_slide_return(RoundSlideExit exit);

struct RoundHint { uint32_t saved_a9, winner; };
struct HintBoxZoom { uint32_t box, step, scale; };
struct PowerupSlide { uint32_t side, request, choice, y; };
struct AwardBarSlide { uint32_t target, velocity; };
enum class RoundCurtain { closing, opening };
struct BonusMessageSlide { uint32_t side, remaining; };
struct DelayedMoveName { uint32_t image; };
struct PerfectCopy { uint32_t image; };
struct SparkleTrack { uint32_t point; };
struct DissolveBatch { unsigned remaining; };
struct ScreenScaleRestore { uint32_t ground, display_type; };
enum class PanelExit {
    hints_closed, hints_opened, progress_opened, selection_lines_closed,
    match_opened, gameplay_doors_closed, scroll_doors_closed, selection_doors_closed, count
};
struct PanelTransition {
    PanelExit exit;
    uint32_t image_task = 0;

    bool uses_doors() const { return exit >= PanelExit::match_opened; }
    bool opens() const
    {
        return exit == PanelExit::hints_opened || exit == PanelExit::progress_opened || exit == PanelExit::match_opened;
    }
    bool has_image_task() const { return exit == PanelExit::progress_opened || exit == PanelExit::match_opened; }
    unsigned words() const { return has_image_task() ? 2u : 1u; }
};

uint32_t legacy_panel_return(PanelExit exit);

enum class NestedScreenExit { story_pages, credits_backdrop, game_over_backdrop, hidden_backdrop, score_attract };
struct NestedScreenContinuation {
    NestedScreenExit exit;
    uint32_t stack;
};
uint32_t legacy_nested_screen_return(NestedScreenExit exit);

enum class ButtonWaitExit {
    operator_message, aama, gameplay, copyright_first, copyright_second, tips,
    sports_logo, title, title_alternate, bio, hints, dcs, round, match,
    score_intercontinental, score_world, score_tag, score_pin, score_streak, count
};
struct ButtonWaitContinuation {
    ButtonWaitExit exit;
    uint32_t stack;
};
uint32_t legacy_button_wait_return(ButtonWaitExit exit);

enum class AttractExit {
    dcs, sports, gameplay_first, credits_first, title, gameplay_second, credits_second, hints, tips, bios,
    bios_tips, operator_message, credits_long, copyright, aama,
    operator_backdrop, operator_scale, aama_gradient, tips_print, tips_dissolve, bio_dissolve, credit_page,
    secret_first, secret_second, secret_third, secret_fourth, secret_fifth, secret_sixth,
    score_intercontinental, score_world, score_tag, score_pin, score_streak, count
};
struct AttractContinuation {
    AttractExit exit;
    uint32_t stack;
};
uint32_t legacy_attract_return(AttractExit exit);

enum class MatchPromptExit { belt, mode };
struct MatchChoiceInput { uint32_t previous, cursor; };
struct MatchChoiceFlash { uint32_t selected; };
struct MatchPrompt {
    MatchPromptExit exit;
    uint32_t saved_a2, saved_a3;
    std::variant<std::monostate, MatchChoiceInput, MatchChoiceFlash> nested;
};

using PresentationContinuation = std::variant<RoundHint, HintBoxZoom, PowerupSlide, AwardBarSlide, RoundCurtain,
                                              BonusMessageSlide, DelayedMoveName, PerfectCopy, SparkleTrack,
                                              PanelTransition, MatchPrompt, NestedScreenContinuation,
                                              DissolveBatch, ScreenScaleRestore>;
using PresentationWords = std::array<uint32_t, 6>;
std::pair<PresentationWords, unsigned> legacy_match_prompt_words(const MatchPrompt &prompt);

enum class MatchFlowExit {
    first_selection, buyin, rumble_buyin, pin_time, pregame, bout, damage_summary,
    rumble_fireworks, title_fireworks, winner_story, rumble_award, title_award, credits, count
};
struct MatchFlowContinuation {
    MatchFlowExit exit;
    uint32_t stack;
};
uint32_t legacy_match_flow_return(MatchFlowExit exit);

enum class WipeCaller {
    select, pin_time, open_credits, close_credits, dcs_logo, generic_display, story,
    champion_intro, champion_solo, champion_team, attract, aama, copyright, sports,
    title, dan, hints, gameplay, secret, ladder, game_over, match, pregame, operator_message, count
};
enum class WipeStage { before_reset, before_return, special_return };
struct ScreenTransition {
    WipeCaller caller;
    WipeStage stage;
    uint32_t wait_slot;
    std::array<uint32_t, 3> original_returns;
    unsigned return_words() const { return stage == WipeStage::special_return ? 3 : 2; }
};

enum class TaskExit { sleep, loop_sleep, end };
// The original fast walk can retain the preceding work's two operands.
// Hold and end requests carry explicit updates until the compatibility boundary.
struct WalkCarryover {
    std::optional<uint32_t> movement;
    std::optional<uint32_t> facing;
};
struct TaskYield {
    TaskExit kind;
    uint32_t wake;
    WalkCarryover walk;
};

// Current owner of the main process pass. RAM stack depth remains visible to the RNG.
struct ProcessFrame {
    enum Phase { disabled, external, starting, dispatching, waiting };
    Phase phase = disabled;
    uint32_t return_slot = 0;
    uint32_t legacy_return = 0;
    // A screen can wait inside a running process while the main queue still owns its stack slot.
    std::optional<uint32_t> display_timer;
    std::optional<ScreenTransition> transition;
    // Only live while a directly invoked task hands control back to its scheduler.
    std::optional<TaskYield> yielded;

    bool owns_queue() const { return phase == dispatching || phase == waiting; }
};
}

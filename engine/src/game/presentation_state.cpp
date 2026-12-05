// The presentation words and their projection, moved out of the machine.
#include "game/presentation_state.h"

#include "game/state_access.h"

namespace wwf::game {

std::pair<PresentationWords, unsigned> legacy_presentation_words(const machine::Machine &m,
                                                                 const PresentationContinuation &task)
{
    if (const auto *hint = std::get_if<RoundHint>(&task))
        return {{hint->winner, hint->saved_a9, symbol(m, "LIFEBAR::__blk375#not_end.after_show_dufus_messages")}, 3};
    if (const auto *zoom = std::get_if<HintBoxZoom>(&task))
        return {{zoom->box, zoom->step, zoom->scale}, 3};
    if (const auto *slide = std::get_if<PowerupSlide>(&task))
        return {{slide->y, slide->choice, slide->request, slide->side, symbol(m, "__blk526#wait_die")}, 5};
    if (const auto *bar = std::get_if<AwardBarSlide>(&task))
        return {{bar->velocity, bar->target}, 2};
    if (const auto *bonus = std::get_if<BonusMessageSlide>(&task)) {
        if (bonus->remaining) return {{bonus->remaining, bonus->side}, 2};
        return {{bonus->side}, 1};
    }
    if (const auto *name = std::get_if<DelayedMoveName>(&task)) return {{name->image}, 1};
    if (const auto *copy = std::get_if<PerfectCopy>(&task)) return {{copy->image}, 1};
    if (const auto *sparkle = std::get_if<SparkleTrack>(&task)) return {{sparkle->point}, 1};
    if (const auto *batch = std::get_if<DissolveBatch>(&task)) return {{batch->remaining}, 1};
    if (const auto *scale = std::get_if<ScreenScaleRestore>(&task)) return {{scale->ground, scale->display_type}, 2};
    if (const auto *panel = std::get_if<PanelTransition>(&task))
        return {{legacy_panel_return(panel->exit), panel->image_task}, panel->words()};
    if (const auto *prompt = std::get_if<MatchPrompt>(&task)) return legacy_match_prompt_words(*prompt);
    if (const auto *nested = std::get_if<NestedScreenContinuation>(&task))
        return {{legacy_nested_screen_return(nested->exit)}, 1};
    const bool opening = std::get<RoundCurtain>(task) == RoundCurtain::opening;
    return {{symbol(m, opening ? "LIFEBAR::dont_update_clock.after_open_vert_screen_line"
                              : "LIFEBAR::NO_LOWER.after_close_vert_screen_line")}, 1};
}

void project_presentation_taunt_word(machine::Machine &m, uint32_t owner, uint32_t stack,
                                     const PresentationContinuation &task)
{
    if (owner - m.cpu.process_ram_base >= GSP_PROCESS_NORMAL_BITS) return;
    const auto index = (owner + GSP_PROCESS_TAUNT_WORD_BITS - stack) / 32;
    if (index >= PresentationWords{}.size()) return;
    const auto [words, size] = legacy_presentation_words(m, task);
    if (index < size) process_slot(m, owner)->round_taunt_word.set(words[index]);
}

}  // namespace wwf::game

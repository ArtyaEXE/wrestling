// PROGRESS.ASM: the pre-match title and play-mode prompts.
#include "game/match_flow.h"
#include "game/training.h"
#include "game/lifebar.h"
#include "game/select_navigation.h"
#include <algorithm>
#include "game/high_scores.h"
#include "game/text_render.h"
#include "game/cmos.h"
#include "game/progress_ladder.h"
#include "game/background.h"
#include "game/sound_effects.h"
#include "game/palette.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/game.h"
#include "xlat/eq.h"
#include "game/execution.h"

namespace wwf::game {
namespace L = eq::lifebar_asm;
namespace {
struct {
    uint32_t objects, sleep, top_plate, white_plate, yellow_text, white_text;
    uint32_t cursors, suicide, palette_cycle;
    uint32_t world_y, question_type;
} prompt;
// The third solo choice: a TRAINING plate, one object per letter, and two glow/shadow halves.
struct {
    std::array<uint32_t, 8> glyphs;
    uint32_t silver, gold, status, current, opponents, ask, init_ladder, next_opponent, close, life;
} practice;
bool three_choices() { return training && training->plate; }
uint32_t text_dim, text_next, after_flash_return, after_pick, after_choice;
uint32_t belt_return, mode_return;
native::Probe highlighted("hilight: choice"), blink("flash_it: a flash");

enum class PromptStage { question, choosing, flashing };

unsigned nested_words(PromptStage stage)
{
    return stage == PromptStage::choosing ? 3 : stage == PromptStage::flashing ? 2 : 0;
}

std::optional<MatchPromptExit> prompt_exit(uint32_t parent)
{
    if (!parent) return std::nullopt;
    if (parent == belt_return) return MatchPromptExit::belt;
    if (parent == mode_return) return MatchPromptExit::mode;
    return std::nullopt;
}

uint32_t legacy_prompt_parent(MatchPromptExit exit) { return exit == MatchPromptExit::belt ? belt_return : mode_return; }

std::optional<MatchPrompt> decode_question(const PresentationWords &words, unsigned offset)
{
    const auto exit = prompt_exit(words[offset + 2]);
    if (!exit) return std::nullopt;
    return MatchPrompt{*exit, words[offset + 1], words[offset], {}};
}

MatchPrompt *pending_prompt(gsp_t *c, PromptStage stage)
{
    const auto owner = Process(c).base;
    auto *slot = presentation_task(c, owner);
    if (!slot) return nullptr;
    const auto width = nested_words(stage);
    auto *state = resume_presentation<MatchPrompt>(c, owner, *slot, 3 + width,
        [stage, width](const PresentationWords &words) -> std::optional<MatchPrompt> {
            auto saved = decode_question(words, width);
            if (!saved) return std::nullopt;
            if (stage == PromptStage::choosing) {
                if (words[2] != after_choice || saved->exit != MatchPromptExit::mode) return std::nullopt;
                saved->nested = MatchChoiceInput{words[0], words[1]};
            } else if (stage == PromptStage::flashing) {
                if (words[1] != after_pick || words[0] > 1) return std::nullopt;
                saved->nested = MatchChoiceFlash{words[0]};
            }
            return saved;
        });
    return state && state->nested.index() == static_cast<unsigned>(stage) ? state : nullptr;
}

bool prepare_nested_prompt(gsp_t *c, PromptStage stage, bool from_board_entry)
{
    const auto owner = Process(c).base;
    auto *slot = presentation_task(c, owner);
    if (!slot) return false;
    if (from_board_entry) {
        const auto words = read_presentation_words(c, owner, 4);
        const auto parent = stage == PromptStage::choosing ? after_choice : after_pick;
        if (slot->presentation || !words || (*words)[0] != parent) return false;
        const auto saved = decode_question(*words, 1);
        if (!saved) return false;
        c->r[A12] += 32;
        restore_presentation(*slot, *saved);
    }
    const auto *question = pending_prompt(c, PromptStage::question);
    if (!question) return false;
    auto next = *question;
    if (stage == PromptStage::choosing) {
        if (next.exit != MatchPromptExit::mode) return false;
        next.nested = MatchChoiceInput{c->r[A10], c->r[A8]};
    } else {
        next.nested = MatchChoiceFlash{c->r[A9]};
    }
    c->r[A12] -= nested_words(stage) * 32;
    revise_presentation(c, owner, *slot, next);
    return true;
}

void finish_nested_prompt(gsp_t *c, const MatchPrompt &prompt_state, PromptStage stage)
{
    auto next = prompt_state;
    next.nested = std::monostate{};
    c->r[A12] += nested_words(stage) * 32;
    const auto owner = Process(c).base;
    revise_presentation(c, owner, *presentation_task(c, owner), next);
}

// The original saves A0, A9, A10 and A11 before calling the palette allocator.
bool highlight_prompt(gsp_t *c)
{
    native::hit(highlighted);
    const auto choice = three_choices() ? c->r[A9] : uint32_t(c->r[A9] != 0), saved_a0 = c->r[A0];
    for (unsigned slot = 0; slot < 8; ++slot) {
        const auto object = rd_long(c, prompt.objects + 32 * slot);
        const auto control = rd_word(c, object + eq::display::OCTRL);
        const bool glow = slot % 4 < 2;
        const bool show = glow == (choice == slot / 4);
        c->r[A14] = show ? control | 2u : control & ~2u;
        wr_word(c, object + eq::display::OCTRL, c->r[A14]);
    }
    for (unsigned index = 0; index < 4; ++index) {
        const bool selected = choice == index / 2;
        const auto palette = (index & 1) ? (selected ? prompt.yellow_text : prompt.white_text)
                                         : (selected ? prompt.top_plate : prompt.white_plate);
        const auto color = load_palette_color(c, palette, 5);
        const auto object = rd_long(c, prompt.objects + 32 * (8 + index));
        wr_word(c, object + eq::display::OPAL, color);
        GSP_NZ(c, object);
        c->v = 0;
    }
    if (three_choices()) {
        const bool selected = choice == 2;
        const auto plate = load_palette_color(c, selected ? prompt.top_plate : prompt.white_plate, 5);
        wr_word(c, training->plate + eq::display::OPAL, plate);
        const auto letters = load_palette_color(c, selected ? practice.gold : practice.silver, 5);
        for (auto letter : training->letters) wr_word(c, letter + eq::display::OPAL, letters);
        for (unsigned i = 0; i < training->surround.size(); ++i) {
            const auto control = training->surround[i] + eq::display::OCTRL;
            const auto flags = rd_word(c, control);
            wr_word(c, control, (i < 2) == selected ? flags | 2u : flags & ~2u);
        }
    }
    c->r[A0] = saved_a0;
    return true;
}

template<bool Bright>
int flash_phase(gsp_t *c)
{
    if constexpr (Bright) native::hit(blink);
    const auto address = c->r[A8] + eq::display::OCTRL;
    const auto control = rd_word(c, address);
    c->n = control >> 31;
    c->v = 0;
    c->r[A9] = Bright ? (control | 8u) & ~2u : (control & ~8u) | 2u;
    c->z = c->r[A9] == 0;
    store_field(c, address, 0, c->r[A9]);
    return sleep(c, prompt.sleep, 3, Bright ? text_dim : text_next);
}

int begin_flash(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = gsp_add(c, prompt.objects, (r[A9] ? 10u : 8u) * 32, 0);
    r[A8] = three_choices() && r[A9] == 2 ? training->plate : load_field(c, r[A10], 1);
    r[A9] = 0x1f1f;
    store_field(c, r[A8] + eq::display::OCONST, 0, r[A9]);
    r[A11] = 3;
    return flash_phase<true>(c);
}

int remove_prompt_plates(gsp_t *c);

int start_flash(gsp_t *c, bool from_board_entry)
{
    if (translated_modules()) {
        if (!from_board_entry) save_process_word(c, after_pick);
        c->r[A12] -= c->fs[1];
        store_field(c, c->r[A12], 1, c->r[A9]);
    } else if (!prepare_nested_prompt(c, PromptStage::flashing, from_board_entry)) {
        return invalid_presentation(c);
    }
    return begin_flash(c);
}

int dim_flash(gsp_t *c)
{
    if (!translated_modules() && !pending_prompt(c, PromptStage::flashing)) return invalid_presentation(c);
    return flash_phase<false>(c);
}

int finish_flash(gsp_t *c)
{
    if (!translated_modules()) {
        const auto *state = pending_prompt(c, PromptStage::flashing);
        if (!state) return invalid_presentation(c);
        if (--c->r[A11]) return flash_phase<true>(c);
        set_result_flags(c, c->r[A9] = std::get<MatchChoiceFlash>(state->nested).selected);
        finish_nested_prompt(c, *state, PromptStage::flashing);
        c->r[A7] = after_flash_return;
        return remove_prompt_plates(c);
    }
    if (--c->r[A11]) return flash_phase<true>(c);
    c->r[A9] = rd_long(c, c->r[A12]);
    GSP_NZ(c, c->r[A9]);
    c->v = 0;
    c->r[A12] += c->fs[1];
    set_program_counter(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
    c->r[A7] = after_flash_return;
    return program_counter(c) == after_pick ? remove_prompt_plates(c) : 1;
}
uint32_t cursor_dim, cursor_next;
native::Probe cursorMoved("set_pcurs_pos: changed row"), cursorSkipped("flash_pcurs: nothing picked"),
              cursorBlink("flash_pcurs: a flash");

bool position_cursors(gsp_t *c)
{
    c->r[A8] = prompt.cursors;
    for (unsigned player = 0; player < 2; ++player) {
        const auto cursor = rd_long(c, c->r[A8]);
        c->r[A8] += 32;
        const uint32_t row = (c->r[A9] & (1u << player)) ? 440 : 349;
        c->r[A2] = rd_word(c, cursor + eq::display::OYPOS);
        if (c->r[A2] != row) {
            native::hit(cursorMoved);
            if (!call_cpp<play_sound_effect>(c, {{A0, 0xc7}}, 3)) return false;
        }
        wr_word(c, cursor + eq::display::OYPOS, row);
        c->r[A0] = rd_long(c, c->r[A8]);
        c->r[A8] += 32;
        c->r[A1] = gsp_sub(c, row, 8, 0);
        wr_word(c, c->r[A0] + eq::display::OYPOS, c->r[A1]);
    }
    return true;
}

template<bool Bright>
int cursor_phase(gsp_t *c)
{
    const auto address = c->r[A9] + eq::display::OCTRL;
    if constexpr (Bright) {
        native::hit(cursorBlink);
        const auto control = rd_word(c, address);
        c->n = control >> 31;
        c->v = 0;
        c->r[A8] = (control | 8u) & ~2u;
    } else {
        // The dim phase uses the value saved before sleep, even if the object changed.
        c->r[A8] = (c->r[A8] & ~8u) | 2u;
    }
    c->z = c->r[A8] == 0;
    store_field(c, address, 0, c->r[A8]);
    return sleep(c, prompt.sleep, 3, Bright ? cursor_dim : cursor_next);
}

int start_cursor_flash(gsp_t *c)
{
    GSP_NZ(c, c->r[A10]);
    c->v = 0;
    if (!c->r[A10]) {
        native::hit(cursorSkipped);
        return die(c, prompt.suicide);
    }
    c->r[A10] = prompt.cursors;
    if (c->r[A11]) c->r[A10] = gsp_add(c, c->r[A10], 64, 0);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xcb}})) return 1;
    c->r[A9] = rd_long(c, c->r[A10]);
    c->r[A14] = 0x0101;
    store_field(c, c->r[A9] + eq::display::OCONST, 0, c->r[A14]);
    c->r[A11] = 3;
    return cursor_phase<true>(c);
}

int finish_cursor_blink(gsp_t *c)
{
    if (--c->r[A11]) return cursor_phase<true>(c);
    return die(c, prompt.suicide);
}

struct {
    uint32_t belt, rumble, bar, shadow, bar_palette, shadow_process;
    uint32_t id, title, mode, plates, title_labels, mode_labels, top, bottom;
    uint32_t object_list, bad_audit, after_return;
    uint32_t setup_wake, scroll_wake, placed_wake, input_wake, cleanup_wake;
} question;
native::Probe scrollTick("get ready: the question box comes down: a tick"), independent("get ready: the question box: ind_select"),
              boxTick("get ready: question box: a tick");

bool create_training_choice(gsp_t *c, uint32_t flags)
{
    constexpr uint32_t center = 200, middle = 470;
    auto place = [&](uint32_t &object, uint32_t image, uint32_t x, uint32_t y, uint32_t z, uint32_t palette) {
        const std::initializer_list<std::pair<int, uint32_t>> args = {
            {A0, x << 16}, {A1, y << 16}, {A2, image}, {A3, z}, {A4, flags},
            {A5, 0}, {A6, 0}, {A7, 0}};
        if (palette) {
            if (!call_cpp<begin_palette_object>(c, args, 5)) return false;
            wr_word(c, c->r[A8] + eq::display::OPAL, load_palette_color(c, palette));
        } else if (!call_cpp<begin_object>(c, args)) {
            return false;
        }
        object = c->r[A8];
        return true;
    };
    for (unsigned i = 0; i < 4; ++i) {
        if (!place(training->surround[i], rd_long(c, question.plates + 32 * i), center, middle, 0x1800 + i, 0)) return false;
        if (i < 2) {
            const auto control = c->r[A8] + eq::display::OCTRL;
            wr_word(c, control, rd_word(c, control) & ~2u);
        }
    }
    if (!place(training->plate, rd_long(c, question.title_labels), center, middle, 0x1890, prompt.white_plate))
        return false;
    unsigned width = 0;
    for (auto glyph : practice.glyphs) width += rd_word(c, glyph + eq::sys::ISIZEX) + 1;
    unsigned x = center - width / 2;
    for (unsigned i = 0; i < practice.glyphs.size(); ++i) {
        const auto glyph = practice.glyphs[i];
        if (!place(training->letters[i], glyph, x, middle - 10, 0x18b0, practice.silver)) return false;
        x += rd_word(c, glyph + eq::sys::ISIZEX) + 1;
    }
    return true;
}

int draw_question(gsp_t *c)
{
    c->r[A9] = 0;
    const bool two_players = rd_word(c, prompt.question_type) != 0;
    if (training) *training = {};
    const bool solo = training && !two_players;
    wr_word(c, two_players ? question.rumble : question.belt, 0);
    const auto flags = eq::sys::DMAWNZ | eq::display::M_3D;
    if (!call_cpp<begin_palette_object>(c, {{A0, 10u << 16}, {A1, 286u << 16}, {A2, question.bar},
             {A3, 0x2000}, {A4, flags}, {A5, 0}, {A6, 0}, {A7, 0}, {B0, question.bar_palette}})) return 1;
    if (!call_cpp<begin_object>(c, {{A0, 13u << 16}, {A1, 295u << 16}, {A2, question.shadow}, {A3, 0x1fff},
             {A4, eq::sys::DMAWNZ}, {A5, 0}, {A6, 0}, {A7, 0}})) return 1;
    if (!create(c, eq::game::FLASH_PID, question.shadow_process) ||
        !call_cpp<colour_cycle_blue>(c) || !call_cpp<setup_message>(c, {{A2, after_flash_return}})) return 1;
    wr_word(c, question.id, eq::game::TYPTEXT | eq::game::SUBOVRHED);
    if (!call_cpp<print_centered_text>(c, {{A0, rd_word(c, prompt.question_type)}, {A4, (two_players || solo) ? question.mode : question.title}})) return 1;
    for (unsigned slot = 0; slot < 12; ++slot) {
        const bool label = slot >= 8;
        const unsigned index = label ? slot - 8 : slot;
        const bool lower = index >= (label ? 2u : 4u);
        const auto table = label ? (two_players ? question.mode_labels : question.title_labels) : question.plates;
        if (label) c->r[B0] = prompt.white_text;
        // The original saves its Z coordinate across both object constructors.
        const std::initializer_list<std::pair<int, uint32_t>> arguments =
                  {{A0, (lower ? 201u : 200u) << 16}, {A1, (solo ? (lower ? 398u : 326u) : (lower ? 440u : 349u)) << 16},
                   {A2, rd_long(c, table + 32 * index)}, {A3, 0x1800 + 16 * slot},
                   {A4, flags}, {A5, 0}, {A6, 0}, {A7, 0}};
        if (!(label ? call_cpp<begin_palette_object>(c, arguments, 2) : call_cpp<begin_object>(c, arguments, 2))) return 1;
        wr_long(c, prompt.objects + 32 * slot, c->r[A8]);
    }
    if (solo && !create_training_choice(c, flags)) return 1;
    for (unsigned slot = 2; slot < 6; ++slot) {
        const auto control = rd_long(c, prompt.objects + 32 * slot) + eq::display::OCTRL;
        wr_word(c, control, rd_word(c, control) & ~2u);
    }
    unsigned slot = 8;
    for (auto palette : {prompt.top_plate, prompt.yellow_text, prompt.white_plate, prompt.white_text}) {
        const auto color = load_palette_color(c, palette);
        wr_word(c, rd_long(c, prompt.objects + 32 * slot++) + eq::display::OPAL, color);
    }
    c->r[A10] = prompt.objects;
    c->r[A11] = 0;
    c->r[A9] = prompt.objects;
    c->r[A8] = question.top;
    if (!create(c, eq::game::PCYC_PID, prompt.palette_cycle)) return 1;
    c->r[A8] = question.bottom;
    c->r[A9] = prompt.objects + 128;
    if (!create(c, eq::game::PCYC_PID, prompt.palette_cycle)) return 1;
    return sleep(c, prompt.sleep, 2, question.setup_wake);
}

int start_question(gsp_t *c, MatchPromptExit exit, unsigned words)
{
    if (translated_modules()) {
        if (words == 3) push_process_return(c, legacy_prompt_parent(exit));
        save_process_word(c, c->r[A2]);
        save_process_word(c, c->r[A3]);
    } else if (!reserve_presentation(c, Process(c).base, MatchPrompt{exit, c->r[A2], c->r[A3], {}}, words)) {
        return 1;
    }
    return draw_question(c);
}

int start_saved_question(gsp_t *c)
{
    if (translated_modules()) return start_question(c, MatchPromptExit::belt, 2);
    const auto words = read_presentation_words(c, Process(c).base, 1);
    const auto exit = words ? prompt_exit((*words)[0]) : std::nullopt;
    return exit ? start_question(c, *exit, 2) : invalid_presentation(c);
}

int scroll_prompt(gsp_t *c)
{
    if (!translated_modules() && !pending_prompt(c, PromptStage::question)) return invalid_presentation(c);
    native::hit(scrollTick);
    const auto next = rd_long(c, prompt.world_y) + (24u << 16);
    const bool placed = static_cast<int32_t>(next) >= (252 << 16);
    wr_long(c, prompt.world_y, placed ? 255u << 16 : next);
    if (!call_cpp<update_main_background>(c)) return 1;
    return sleep(c, prompt.sleep, 1, placed ? question.placed_wake : question.scroll_wake);
}

int show_question(gsp_t *c)
{
    if (!translated_modules() && !pending_prompt(c, PromptStage::question)) return invalid_presentation(c);
    c->r[A9] = rd_word(c, prompt.question_type);
    if (c->r[A9] && !call_cpp<make_cursors>(c)) return 1;
    c->r[A9] = c->r[A10] = 0;
    { Frame f(c); screen_relative_off(c, question.object_list); }
    if (!call_cpp<play_sound_effect>(c, {{A0, 18}})) return 1;
    return scroll_prompt(c);
}

int wait_choice(gsp_t *c)
{
    if (c->r[A10] != c->r[A9]) {
        if (!call_cpp<play_sound_effect>(c, {{A0, 0xc7}})) return 1;
        c->r[A10] = c->r[A9];
        Frame highlight_frame(c);
        if (!highlight_prompt(c)) return 1;
    }
    return sleep(c, prompt.sleep, 1, question.input_wake);
}

int ask_question(gsp_t *c)
{
    if (!translated_modules() && !pending_prompt(c, PromptStage::question)) return invalid_presentation(c);
    if (rd_word(c, prompt.question_type)) {
        native::hit(independent);
        if (translated_modules()) save_process_word(c, after_choice);
        else if (!prepare_nested_prompt(c, PromptStage::choosing, false)) return invalid_presentation(c);
        return start_independent_choice(c);
    }
    c->r[A11] = 4 * eq::display::TSEC;
    return wait_choice(c);
}

int record_choice(gsp_t *c)
{
    const bool two_players = rd_word(c, prompt.question_type) != 0;
    const bool picked_training = three_choices() && c->r[A9] == 2;
    if (picked_training) {
        training->player_mask = rd_word(c, practice.status);
        training_requested = false;
        // Prepare the single random opponent here, where both finish paths can see it.
        if (!call(c, practice.init_ladder) ||
            !call(c, practice.next_opponent, {{A10, rd_long(c, practice.current)}})) return 0;
        wr_word(c, practice.opponents, c->r[A1] >> 24);
        wr_word(c, practice.ask, 0);
        // Both training meters are full from the choice: the fighters appeared before it, with empty ones.
        const unsigned human = rd_word(c, practice.status) == 2 ? 1u : 0u;
        for (unsigned number : {human, 2u})
            wr_word(c, practice.life + number * L::PLT_SIZE + L::PLT_COMBO_SIZE, kFullCombo);
    }
    wait_for_mode_confirmation = false;
    wr_word(c, two_players ? question.rumble : question.belt, picked_training ? 0 : c->r[A9]);
    const auto audit = two_players ? (c->r[A9] ? eq::audit::AUD_ROYALRUM : eq::audit::AUD_HEADTOHEAD)
                                  : (c->r[A9] ? eq::audit::AUD_WWF : eq::audit::AUD_INTERCON);
    if (!picked_training) increment_game_counter(c, audit, question.bad_audit);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xcb}})) return 1;
    return start_flash(c, false);
}

int read_buttons(gsp_t *c)
{
    if (!translated_modules() && !pending_prompt(c, PromptStage::question)) return invalid_presentation(c);
    native::hit(boxTick);
    if (three_choices() && training_requested) {
        // TRAINING from the main menu: the third choice is preselected, the player confirms it.
        wait_for_mode_confirmation = true;
        c->r[A9] = 2;
    }
    if (poll_held_controls(c, HeldControls::active_buttons) != 0) return record_choice(c);
    const auto sticks = poll_held_controls(c, HeldControls::active_sticks);
    if (three_choices()) {
        const unsigned dir = c->r[A0] & 3u;
        if (dir && dir != training->direction) {
            const int next = static_cast<int>(c->r[A9]) + (dir == 1 ? -1 : 1);
            c->r[A9] = std::clamp(next, 0, 2);
        }
        training->direction = dir;
        // The training build's three choices all wait for the player: no arcade countdown picks one.
    } else if (sticks == 0) {
        if (!wait_for_mode_confirmation && !--c->r[A11]) return record_choice(c);
    } else if (c->r[A0] & 1u) {
        c->r[A9] &= ~1u;
    } else if (c->r[A0] & 2u) {
        c->r[A9] |= 1u;
    }
    return wait_choice(c);
}

int remove_prompt_plates(gsp_t *c)
{
    for (auto slot : {0u, 1u, 4u, 5u}) {
        c->r[A9] = prompt.objects + 32 * (slot | 1u);
        if (!remove_foreground_object(c, rd_long(c, prompt.objects + 32 * slot))) return 1;
    }
    return sleep(c, prompt.sleep, 15, question.cleanup_wake);
}

int finish_question(gsp_t *c)
{
    wr_word(c, question.id, 0);
    if (!call_cpp<remove_process_class>(c, {{A0, eq::game::CYCPID}})) return 1;
    if (!translated_modules()) {
        const auto *state = pending_prompt(c, PromptStage::question);
        if (!state) return invalid_presentation(c);
        const auto exit = state->exit;
        c->r[A3] = state->saved_a3;
        set_result_flags(c, c->r[A2] = state->saved_a2);
        finish_presentation(c, *presentation_task(c, Process(c).base), 3);
        c->r[A7] = question.after_return;
        if (training) training->clear_prompt();
        if (training_match()) {
            // TRAINING, standalone (wwf_game): the experiments route — the single opponent was prepared at the choice
            // and the way out is the normal pair presentation, then the match. Without this the standalone fell into
            // the championship's belt prompt (the INTERCONTINENTAL TITLE intro and the ladder).
            return close_pregame_to_match(c);
        }
        return finish_belt_prompt(c, exit);
    }
    c->r[A3] = rd_long(c, c->r[A12]);
    c->r[A2] = rd_long(c, c->r[A12] + 32);
    GSP_NZ(c, c->r[A2]);
    c->v = 0;
    set_program_counter(c, rd_long(c, c->r[A12] + 64));
    c->r[A12] += 96;
    c->r[A7] = question.after_return;
    if (training_match()) {
        // TRAINING: one opponent was prepared at the choice (INIT_LADDER_TABLE, NEXT_IN_LADDER in record_choice), so
        // the pregame goes straight to the normal pair presentation and the match: no tournament ladder screen. The
        // championships keep the ladder and its animations.
        training->clear_prompt();
        return close_pregame_to_match(c);
    }
    if (training) training->clear_prompt();
    return resume_game_flow(c);
}

uint32_t palette_wake;
native::Probe paletteStep("palette_cycle: a step");

int next_prompt_palette(gsp_t *c)
{
    // Both prompt palette tables wrap at their zero terminator.
    auto palette = rd_long(c, c->r[A10]);
    if (!palette) {
        c->r[A10] = c->r[A8];
        c->r[A11] = c->r[A9];
        palette = rd_long(c, c->r[A10]);
    }
    c->r[A10] += 32;
    native::hit(paletteStep);
    const auto color = load_palette_color(c, palette);
    for (const auto offset : {0u, 32u}) {
        c->r[A14] = rd_long(c, c->r[A11] + offset);
        wr_word(c, c->r[A14] + eq::display::OPAL, color);
    }
    if (three_choices() && c->r[A11] == prompt.objects) {
        for (unsigned i : {0u, 1u}) wr_word(c, training->surround[i] + eq::display::OPAL, color);
    }
    GSP_NZ(c, c->r[A14]);
    c->v = 0;
    return sleep(c, prompt.sleep, 4, palette_wake);
}

int start_palette_cycle(gsp_t *c)
{
    c->r[A10] = c->r[A8];
    c->r[A11] = c->r[A9];
    return next_prompt_palette(c);
}

} // namespace

std::pair<PresentationWords, unsigned> legacy_match_prompt_words(const MatchPrompt &state)
{
    const auto parent = legacy_prompt_parent(state.exit);
    if (const auto *choice = std::get_if<MatchChoiceInput>(&state.nested))
        return {{choice->previous, choice->cursor, after_choice, state.saved_a3, state.saved_a2, parent}, 6};
    if (const auto *flash = std::get_if<MatchChoiceFlash>(&state.nested))
        return {{flash->selected, after_pick, state.saved_a3, state.saved_a2, parent}, 5};
    return {{state.saved_a3, state.saved_a2, parent}, 3};
}

bool display_independent_choices(gsp_t *c)
{
    { const Frame frame(c); if (!position_cursors(c)) return false; }
    c->r[A10] = c->r[A9];
    c->r[A9] = c->r[A9] == 3;
    { const Frame frame(c); if (!highlight_prompt(c)) return false; }
    c->r[A9] = c->r[A10];
    return true;
}

int return_from_independent_choice(gsp_t *c, uint32_t parent)
{
    if (parent == after_choice) return record_choice(c);
    set_program_counter(c, parent);
    return 1;
}

bool restore_match_choice_entry(gsp_t *c) { return prepare_nested_prompt(c, PromptStage::choosing, true); }
bool resume_match_choice(gsp_t *c) { return pending_prompt(c, PromptStage::choosing) != nullptr; }

int finish_match_choice(gsp_t *c)
{
    const auto *state = pending_prompt(c, PromptStage::choosing);
    if (!state) return invalid_presentation(c);
    const auto &input = std::get<MatchChoiceInput>(state->nested);
    c->r[A10] = input.previous;
    set_result_flags(c, c->r[A8] = input.cursor);
    finish_nested_prompt(c, *state, PromptStage::choosing);
    return record_choice(c);
}

int start_belt_prompt(gsp_t *c, MatchPromptExit exit) { return start_question(c, exit, 3); }

bool register_match_prompt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_background_scene(s);
    bind_sound_effects(s);
    bind_palette_allocation(s);
    bind_held_controls(s);
    bind_process_lists(s);
    bind_score_rows(s);
    bind_question_cursors(s);
    text_dim = s("PROGRESS::__blk423.flash_it_loop.wake1");
    text_next = s("PROGRESS::__blk423.flash_it_loop.wake2");
    after_flash_return = s("belt_prompt_setup");
    cursor_dim = s("PROGRESS::__blk462.fp_loop.wake1");
    cursor_next = s("PROGRESS::__blk462.fp_loop.wake2");
    palette_wake = s("PROGRESS::__blk423.pc_loop.wake");
    prompt = {s("sel_objects"), s("PRCSLP"), s("DPLT_P2P"), s("DPLT_W_P"), s("WSF_Y_P"), s("WSF_W_P"),
              s("pcurs_obj"), s("SUCIDE"), s("palette_cycle"), s("WORLDTLY"),
              s("question_type")};
    question = {s("belt_type"), s("royal_rumble"), s("MVEBAR_R"), s("SHADOW01"),
                s("DPLT_P_P"), s("JUDDER_SHADOW"),
                s("mess_objid"), s("belt_prompt_string"), s("rr_prompt_string"), s("sel_obj_tbl_t"), s("sel_obj_tbl_t1"),
                s("sel_obj_tbl_t2"), s("TopPalette"), s("BottomPalette"), s("OBJLST"),
                s("BAD_AUD"), s("p1curs"), s("PROGRESS::__blk423.top1.wake"),
                s("PROGRESS::__blk423.move_on_loop.wake"), s("PROGRESS::__blk423.move_done.wake"),
                s("PROGRESS::__blk423.no_change.wake"), s("PROGRESS::__blk423.rr_aud_bypass.wake")};
    if (training) {
        practice = {{s("WGSF18_T"), s("WGSF18_R"), s("WGSF18_A"), s("WGSF18_I"),
                     s("WGSF18_N"), s("WGSF18_I"), s("WGSF18_N"), s("WGSF18_G")},
                    s("WGFS_W_P"), s("WGSF_Y_P"), s("PSTATUS"), s("CURRENT_LADDER"),
                    s("NUM_OPPS"), s("belt_ask"), s("INIT_LADDER_TABLE"), s("NEXT_IN_LADDER"), s("CLOSE_PROGRESS_SCREEN"),
                    s("life_data")};
    }
    after_choice = s("__blk423#norm") - 16;
    after_pick = s("__blk423#rr_aud_bypass") + 112;
    belt_return = s("SELECT::__blk361#oneplyrgm.after_ask_belt_question");
    mode_return = s("SELECT::pregame_show.after_ask_belt_question");
    if (after_choice != question.placed_wake + 176 || after_pick + 400 != question.cleanup_wake)
        error = "unexpected process call layout in ask_belt_question";
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("hilight"), [](gsp_t *c) { return highlight_prompt(c) ? returns(c) : 1; }, "hilight"},
        {s("flash_it"), [](gsp_t *c) { return start_flash(c, true); }, "flash_it"},
        {text_dim, dim_flash, "flash_it: dim"}, {text_next, finish_flash, "flash_it: next blink"},
        {s("set_pcurs_pos"), [](gsp_t *c) { return position_cursors(c) ? returns(c) : 1; }, "set_pcurs_pos"},
        {s("flash_pcurs"), start_cursor_flash, "flash_pcurs"}, {cursor_dim, cursor_phase<false>, "flash_pcurs: dim"},
        {cursor_next, finish_cursor_blink, "flash_pcurs: next blink"},
        {s("ask_belt_question"), start_saved_question, "ask_belt_question"}, {question.setup_wake, show_question, "prompt: setup"},
        {question.scroll_wake, scroll_prompt, "prompt: scroll"}, {question.placed_wake, ask_question, "prompt: ask"},
        {question.input_wake, read_buttons, "prompt: read buttons"}, {question.cleanup_wake, finish_question, "prompt: return"},
        {prompt.palette_cycle, start_palette_cycle, "palette_cycle"},
        {palette_wake, next_prompt_palette, "palette_cycle: wake"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

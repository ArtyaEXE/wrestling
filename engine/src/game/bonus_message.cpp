#include "game/arena_effects.h"
#include "game/crowd_tracks.h"
#include "game/decimal.h"
#include "game/lifebar.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace I = eq::sys;
constexpr uint32_t margin = 25, slide_ticks = 24;
constexpr uint32_t sprite_y = 234u << 16;
constexpr auto message_flags = I::DMAWNZ | D::M_3D | D::M_SCRNREL;
constexpr uint32_t crowd_time = 32, crowd_image = 48;
struct {
    uint32_t flags, damage, combo, wide_combo, wind_image, ones, tens, blue, red;
    uint32_t wind_process, wind_script, wind_wake;
    uint32_t sleep, die, enter_wake, hold_wake, exit_wake;
    std::array<uint32_t, 4> create_return, delete_return;
} message;
native::Probe start("SPECIAL_MESSAGE: start"), digits("SPECIAL_MESSAGE: bonus digits"), tens("SPECIAL_MESSAGE: tens"),
    left("SPECIAL_MESSAGE: left plate"), right("SPECIAL_MESSAGE: right plate"), wind("SPECIAL_MESSAGE: second wind"),
    in("MOVE_IT_ON: a tick"), out("MOVE_IT_OFF: a tick"), hold("SPECIAL_MESSAGE: hold"), done("SPECIAL_MESSAGE: removal"),
    wind_cycle("second wind: animate"), wind_pause("second wind: pause"), wind_done("second wind: finished");

void set_message_flag(gsp_t *c, uint32_t original_side, uint32_t value)
{
    wr_word(c, message.flags + (~original_side & 1u) * 16, value);
}

int play_wind_cycle(gsp_t *c, const ProcessTask &task)
{
    native::hit(wind_cycle);
    const auto track = task.slot + eq::mproc::PDATA;
    wr_long(c, track, message.wind_script);
    wr_word(c, track + crowd_time, 1);
    if (step_crowd_script(c, track) == CrowdFrame::fault ||
        !change_crowd_sprite(c, task.locals.a8, rd_long(c, track + crowd_image))) return 1;
    publish_process_locals(c, task.locals);
    return start_crowd_animation(c, CrowdExit::second_wind, task.locals.a9);
}

int start_wind(gsp_t *c)
{
    auto task = read_process_task(c);
    const auto control = task.locals.a8 + D::OCTRL;
    wr_word(c, control, rd_word(c, control) & ~D::M_FLIPH);
    task.locals.a9 = 3;
    return play_wind_cycle(c, task);
}

int advance_wind(gsp_t *c)
{
    auto task = read_process_task(c);
    task.locals.a9 = take_wind_pause(c) - 1;
    if (task.locals.a9) return play_wind_cycle(c, task);
    native::hit(wind_done);
    return die(c, message.die);
}

int slide_group(gsp_t *c, const ProcessTask &task, uint32_t remaining, bool entering,
                std::optional<uint32_t> plate_flags = {})
{
    native::hit(entering ? in : out);
    move_bonus_message_group(c, task, entering);
    const auto result = sleep_task(c, message.sleep, 1, entering ? message.enter_wake : message.exit_wake, task.locals);
    return finish_task_walk_carryover(c, result, {remaining, plate_flags});
}

int begin_slide(gsp_t *c, const ProcessTask &task, ProcessSlot &slot, uint32_t side, bool entering,
                std::optional<uint32_t> plate_flags = {})
{
    c->r[A12] -= 32; // The board adds a countdown word until the slide ends.
    revise_presentation(c, task.slot, slot, BonusMessageSlide{side, slide_ticks});
    return slide_group(c, task, slide_ticks, entering, plate_flags);
}

int advance_group(gsp_t *c, bool entering)
{
    const auto task = read_process_task(c);
    auto *slot = presentation_task(c, task.slot);
    if (!slot) return invalid_presentation(c);
    const auto *slide = resume_presentation<BonusMessageSlide>(c, task.slot, *slot, 2,
        [](const PresentationWords &words) -> std::optional<BonusMessageSlide> {
            if (!words[0] || words[0] > slide_ticks) return std::nullopt;
            return BonusMessageSlide{words[1], words[0]};
        });
    if (!slide || !slide->remaining) return invalid_presentation(c);
    const auto [side, ticks] = *slide;
    if (ticks > 1) {
        revise_presentation(c, task.slot, *slot, BonusMessageSlide{side, ticks - 1});
        return slide_group(c, task, ticks - 1, entering);
    }
    c->r[A12] += 32;
    revise_presentation(c, task.slot, *slot, BonusMessageSlide{side, 0});
    if (entering) {
        native::hit(hold);
        const auto result = sleep_task(c, message.sleep, 50, message.hold_wake, task.locals);
        return finish_task_walk_carryover(c, result, {0, {}});
    }
    native::hit(done);
    const std::array sprites{task.locals.a8, task.locals.a9, task.locals.a10, task.locals.a11};
    for (unsigned i = 0; i < sprites.size(); ++i) {
        if (i >= 2 && !sprites[i]) continue;
        if (!remove_foreground_object(c, sprites[i], 1, message.delete_return[i]))
            return finish_task_walk_carryover(c, 1, {0, {}});
    }
    finish_presentation(c, *slot, 1);
    set_message_flag(c, side, 0);
    return finish_task_walk_carryover(c, die(c, message.die), {0, {}});
}

int leave_group(gsp_t *c)
{
    const auto task = read_process_task(c);
    auto *slot = presentation_task(c, task.slot);
    if (!slot) return invalid_presentation(c);
    const auto *slide = resume_presentation<BonusMessageSlide>(c, task.slot, *slot, 1,
        [](const PresentationWords &words) { return std::optional{BonusMessageSlide{words[0], 0}}; });
    if (!slide || slide->remaining) return invalid_presentation(c);
    return begin_slide(c, task, *slot, slide->side, false);
}

struct BonusLabel {
    uint32_t image, width, number, higher;
};

BonusLabel measure_label(gsp_t *c, uint32_t image, uint32_t value)
{
    BonusLabel label{image, rd_word(c, image + I::ISIZEX), value, 0};
    if (image != message.damage && image != message.combo) return label;
    label.width += 19;
    label.number = pack_decimal(value);
    label.higher = label.number >> 4;
    if (label.higher) {
        label.image = message.wide_combo;
        label.width += label.higher == 1 ? 17 : 21;
    }
    return label;
}

struct BonusSprites {
    uint32_t label, plate, ones, tens;
    ProcessLocals saved() const { return {label, plate, ones, tens}; }
};

std::optional<uint32_t> add_bonus_digits(gsp_t *c, uint32_t owner, const BonusLabel &label, SpriteStart sprite,
                                          BonusSprites &sprites)
{
    const bool wide = label.image == message.wide_combo;
    if (!wide && label.image != message.damage && label.image != message.combo) return sprites.label;
    native::hit(digits);
    sprite.image = rd_long(c, (wide ? message.ones : message.tens) + (label.number & 15) * 32);
    const auto ones = create_foreground_sprite(c, owner, sprite, message.create_return[1], 10);
    if (!ones) return std::nullopt;
    sprites.ones = *ones;
    if (!(label.higher & 15)) return ones;
    native::hit(tens);
    sprite.image = rd_long(c, message.tens + (label.higher & 15) * 32);
    if (label.higher == 1) sprite.x += 4u << 16;
    const auto tens_sprite = create_foreground_sprite(c, owner, sprite, message.create_return[2], 7);
    if (!tens_sprite) return std::nullopt;
    sprites.tens = *tens_sprite;
    return tens_sprite;
}

bool start_wind_for_label(gsp_t *c, uint32_t owner, const ProcessLocals &saved)
{
    if (rd_long(c, saved.a8 + D::OIMG) != message.wind_image) return true;
    native::hit(wind);
    return spawn_process(c, owner, 0, message.wind_process, saved) ||
           create_child_with_diagnostics(c, owner, 0, message.wind_process, saved, 10);
}

int start_message(gsp_t *c)
{
    const auto [owner, request] = read_process_task(c);
    native::hit(start);
    const bool right_side = (request.a9 & 1) != 0;
    set_message_flag(c, request.a9, 1);
    if (!reserve_presentation(c, owner, BonusMessageSlide{request.a9, 0}, 1)) return 1;
    if (!play_task_sound(c, 0x10)) return 1;
    native::hit(right_side ? right : left);
    const auto label = measure_label(c, request.a8, request.a10);
    const auto width = label.width + 2 * margin;
    const auto x = (right_side ? 410u : margin - width) << 16;
    const auto data = owner + eq::mproc::PDATA;
    wr_long(c, data + 0x120, x);
    wr_long(c, data + 0x100, (right_side ? 410u - width : margin) << 16);

    const auto id = right_side ? G::TYPE_MESS2 : G::TYPE_MESS1;
    const SpriteStart text{label.image, message_flags, id, x, sprite_y, request.a11 + 1, 0, 0};
    const auto created = create_foreground_sprite(c, owner, text, message.create_return[0], 11);
    if (!created || !start_wind_for_label(c, owner, {*created, right_side ? UINT32_MAX : 0, label.number, label.higher})) return 1;
    BonusSprites sprites{*created, 0, label.number, label.higher};
    const auto last = add_bonus_digits(c, owner, label, text, sprites);
    if (!last) return 1;
    // The left placement subtracts a whole-pixel width from the fractional field.
    const auto plate_x = right_side ? rd_long(c, *last + D::OXVAL) - (margin << 16)
                                    : rd_word(c, *last + D::OSIZEX) + margin - 395;
    const auto flags = message_flags | (right_side ? 0 : D::M_FLIPH);
    const SpriteStart plate{right_side ? message.red : message.blue, flags, id, plate_x, sprite_y, request.a11, 0, 0};
    const auto background = create_foreground_sprite(c, owner, plate, message.create_return[3], 2);
    if (!background) return 1;
    sprites.plate = *background;
    return begin_slide(c, {owner, sprites.saved()}, *presentation_task(c, owner), request.a9, true, flags);
}
} // namespace

int resume_second_wind(gsp_t *c)
{
    native::hit(wind_pause);
    return sleep_task(c, message.sleep, 2, message.wind_wake, current_process_locals(c));
}

bool register_bonus_message(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    bind_process_lists(s);
    bind_sound_effects(s);
    message = {s("MESSAGE_FLAGS"), s("xDAMAGE"), s("HITCOMBO"), s("HITCOMBO2"), s("SECWND09"),
               s("WHICH_BONUS_1"), s("WHICH_BONUS_2"), s("MVEBAR_B"), s("MVEBAR_R"),
               s("flash_2ndwind"), s("wind_anim"), s("LIFEBAR::__blk233.flsh.wake"), s("PRCSLP"), s("SUCIDE"),
               s("LIFEBAR::MOVE_IT_ON.wake1"), s("LIFEBAR::MOVE_IT_ON.wake2"), s("LIFEBAR::MOVE_IT_OFF.wake"),
               {s("LIFEBAR::WE_SET_XPOS.after_beginobj"), s("LIFEBAR::WE_HAVE_NUMBERS.after_beginobj"),
                s("LIFEBAR::NO_REPOS_THIS_NUM.after_beginobj"), s("LIFEBAR::BAR_SET.after_beginobj")},
               {s("LIFEBAR::MOVE_IT_OFF.after_delobja8.1"), s("LIFEBAR::MOVE_IT_OFF.after_delobja8.2"),
                s("LIFEBAR::MOVE_IT_OFF.after_delobja8.3"), s("LIFEBAR::NO_A10_3.after_delobja8")}};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("SPECIAL_MESSAGE"), start_message}, {message.wind_process, start_wind}, {message.wind_wake, advance_wind},
        {message.enter_wake, [](gsp_t *c) { return advance_group(c, true); }},
        {message.hold_wake, leave_group},
        {message.exit_wake, [](gsp_t *c) { return advance_group(c, false); }},
    };
    if (!error.empty()) return false;
    for (const auto &[address, entry] : entries) {
        if (register_native_entry(address, entry, "bonus message")) continue;
        error = "cannot register bonus message";
        return false;
    }
    return true;
}
} // namespace wwf::game

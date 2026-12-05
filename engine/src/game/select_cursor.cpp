// SELECT.ASM: position the frame and backing plate over the selected wrestler.
#include "game/sound_effects.h"
#include "game/award_icons.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/select_navigation.h"
#include "game/text_render.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct { uint32_t slots, first_cursor, scramble, mugs, names; } selection;
constexpr uint32_t kHighlight = 0x100, kPlate = 0x120;
native::Probe overlap("select: player two shares player one's slot");

void set_position(gsp_t *c, uint32_t object, uint32_t x, uint32_t y)
{
    wr_word(c, object + eq::display::OXPOS, x);
    wr_word(c, object + eq::display::OYPOS, y);
}

void place_cursor(gsp_t *c)
{
    const auto slot = c->r[A11];
    c->r[A1] = gsp_add(c, slot * 32, selection.slots, 0);
    auto x = rd_word(c, c->r[A1]);
    c->r[A1] += c->fs[0];
    auto y = rd_word(c, c->r[A1]);
    const auto frame = rd_long(c, c->r[A13] + kHighlight);
    set_position(c, rd_long(c, c->r[A13] + kPlate), x, y);
    GSP_NZ(c, c->r[A10]);
    c->v = 0;
    if (c->r[A10]) {
        const auto first = rd_long(c, selection.first_cursor);
        if (!gsp_sub(c, slot, rd_word(c, first + eq::mproc::PA11), 0)) {
            native::hit(overlap);
            x += 2;
            y = gsp_add(c, y, 2, 0);
        }
    }
    set_position(c, frame, x, y);
}

constexpr uint32_t kName = kPlate + 32, kMugshots = kName + 32 + 16;

bool update_name(gsp_t *c)
{
    save_register(c, c->r[A8]);
    save_register(c, c->r[A11]);
    const auto wrestler = rd_word(c, selection.scramble + c->r[A11] * 16);
    const auto image = load_field(c, selection.names + wrestler * 32, 1);
    if (!call_cpp<replace_sprite_image>(c, {{A0, image}, {A8, load_field(c, c->r[A13] + kName, 1)}, {A11, wrestler}}))
        return false;
    c->r[A11] = restore_register(c);
    c->r[A8] = restore_register(c);
    return true;
}

bool erase_mugshot(gsp_t *c)
{
    const auto saved_object = c->r[A8];
    const auto object_list = c->r[A13] + kMugshots;
    for (unsigned i = 0; i < 8; ++i) {
        if (!remove_foreground_object(c, rd_long(c, object_list + i * 32), 4)) return false;
    }
    c->r[A8] = saved_object;
    return true;
}

bool draw_mugshot(gsp_t *c)
{
    const auto player = c->r[A9], slot = c->r[A11], saved_object = c->r[A8];
    const auto saved_a6 = c->r[A6], saved_a7 = c->r[A7], saved_a10 = c->r[A10];
    const auto wrestler = rd_word(c, selection.scramble + slot * 16);
    auto pieces = rd_long(c, selection.mugs + wrestler * 32);
    auto output = c->r[A13] + kMugshots;
    do {
        const auto image = rd_long(c, pieces);
        pieces += 32;
        // The original saves five registers before creating the pieces.
        if (!call_cpp<begin_world_object>(c, {{A0, rd_word(c, player + 0x50) << 16}, {A1, rd_word(c, player + 0x60) << 16},
                  {A2, image}, {A3, 1}, {A4, rd_word(c, player + 0x70)}, {A5, 0}, {A6, 0}, {A7, 0}}, 6)) return false;
        wr_long(c, output, c->r[A8]);
        output += 32;
    } while (rd_long(c, pieces));
    c->r[A2] = 0;
    c->r[A6] = saved_a6;
    c->r[A7] = saved_a7;
    c->r[A8] = saved_object;
    c->r[A10] = saved_a10;
    c->r[A11] = slot;
    return call_cpp<draw_bonus_icons>(c);
}
struct {
    uint32_t sleeper, flash, timeout, waiting;
    uint32_t preferred, which_player, speech, active, pcnt;
    uint32_t input_wake, sync_wake, flash_wake, picked_wake, color_wake, end;
} cursor;
native::Probe color_flash("FLASHME");

// UTIL.ASM FLASHME changes only the four DMA write-mode bits while the constant color is active.
int start_color_flash(gsp_t *c)
{
    native::hit(color_flash);
    const auto color = c->r[A8] + eq::display::OCONST;
    c->r[A0] = rd_word(c, color);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (c->r[A0]) return die(c, cursor.end);
    wr_word(c, color, c->r[A9]);
    write_raw(c, c->r[A8] + eq::display::OCTRL, 4, eq::display::M_CONNON);
    c->fs[0] = 16;
    c->fe[0] = 1;
    return sleep(c, cursor.sleeper, 2, cursor.color_wake);
}

int finish_color_flash(gsp_t *c)
{
    const auto sprite = c->r[A8];
    c->z = 1;
    wr_word(c, sprite + eq::display::OCONST, 0);
    c->r[A0] = eq::display::M_WRNONZ;
    write_raw(c, sprite + eq::display::OCTRL, 4, c->r[A0]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    return die(c, cursor.end);
}

constexpr uint32_t kFlashCounter = 0x2f0;
native::Probe cursorTick("select: cursor wait: a tick"), inputAction("select: cursor: input"),
              randomTick("select: random select: a tick between the cursor's moves"),
              pickedFlash("select: picked: a flash"), pickedTick("select: picked: a tick");

int refresh_cursor(gsp_t *c)
{
    native::hit(cursorTick);
    place_cursor(c);
    for (auto field : {kPlate, kHighlight}) {
        c->r[A8] = rd_long(c, c->r[A13] + field);
        const auto depth = c->r[A8] + eq::display::OZPOS;
        wr_word(c, depth, rd_word(c, depth) ^ 1u);
    }
    c->r[A12] -= 64;
    wr_long(c, c->r[A12] + 32, c->r[A6]);
    wr_long(c, c->r[A12], c->r[A7]);
    return sleep(c, cursor.sleeper, 1, cursor.input_wake);
}

int display_selection(gsp_t *c, bool moved)
{
    if (moved) {
        const auto sound = static_cast<int32_t>(rd_word(c, c->r[A13] + kSelectDestination)) < 0
                               ? rd_word(c, c->r[A9] + 0xe0) : 0xddu;
        if (!call_cpp<play_sound_effect>(c, {{A0, sound}})) return 1;
        const Frame frame(c);
        if (!erase_mugshot(c)) return 1;
    }
    place_cursor(c);
    {
        const Frame frame(c);
        if (!draw_mugshot(c) || !update_name(c)) return 1;
    }
    if (static_cast<int32_t>(rd_word(c, c->r[A13] + kSelectDestination)) < 0) {
        c->r[A6] = 3;
        wr_word(c, c->r[A8] + eq::display::OCONST, 0);
        wr_word(c, c->r[A13] + kFlashCounter, 0);
    }
    return refresh_cursor(c);
}

int flash_pick(gsp_t *c)
{
    native::hit(pickedFlash);
    const auto frame = c->r[A8], ctrl = frame + eq::display::OCTRL;
    wr_word(c, frame + eq::display::OCONST, 0x202);
    wr_word(c, ctrl, rd_word(c, ctrl) ^ eq::display::M_CONZER);
    return sleep(c, cursor.sleeper, 2, cursor.flash_wake);
}

int start_pick_flash(gsp_t *c)
{
    c->r[A8] = rd_long(c, c->r[A13] + kHighlight);
    c->r[A9] = eq::display::TSEC / 4;
    return flash_pick(c);
}

int hold_pick(gsp_t *c)
{
    native::hit(pickedTick);
    return sleep(c, cursor.sleeper, 1, cursor.picked_wake);
}

int end_pick_flash(gsp_t *c)
{
    if (--c->r[A9]) return flash_pick(c);
    const auto ctrl = c->r[A8] + eq::display::OCTRL;
    wr_word(c, ctrl, rd_word(c, ctrl) & ~eq::display::M_CONZER);
    wr_word(c, c->r[A8] + eq::display::OZPOS, 5);
    c->r[A8] = rd_long(c, c->r[A13] + kPlate);
    wr_word(c, c->r[A8] + eq::display::OZPOS, 2);
    return hold_pick(c);
}

int confirm(gsp_t *c)
{
    const auto player = c->r[A10];
    uint32_t palette = 0;
    c->r[A0] = player;
    get_stick_val_cur(c);
    if (c->r[A0]) {
        c->r[A0] = player;
        get_but_val_cur(c);
        const auto buttons = c->r[A0];
        if (buttons & 1) palette = 4;
        else if (buttons & 16) palette = 7;
        else if (buttons & 4) palette = 5;
        else if (buttons & 8) palette = 6;
    }
    wr_word(c, cursor.preferred + (player ? 16 : 0), palette);
    const auto id = eq::game::TYPTEXT | (player ? eq::game::SUBMES2 : eq::game::SUBMES1);
    delete_objects_by_id(c, id);
    const auto wrestler = rd_word(c, selection.scramble + 16 * c->r[A11]);
    c->r[A8] = rd_long(c, c->r[A9] + 0xc0);
    wr_word(c, c->r[A8], wrestler);
    wr_word(c, cursor.which_player + player * 16, wrestler);
    if (!create(c, eq::game::SEL_SPCH_PID1 + player, cursor.speech) ||
        !call_cpp<play_sound_effect>(c, {{A0, rd_word(c, c->r[A9] + 0xf0)}})) return 1;
    wr_word(c, cursor.active, rd_word(c, cursor.active) & ~(player + 1));
    if (rd_word(c, cursor.pcnt) & 1) return start_pick_flash(c);
    return sleep(c, cursor.sleeper, 1, cursor.sync_wake);
}

bool begin_random_selection(gsp_t *c)
{
    const auto prompt = random_selection_prompt(c->r[A10] != 0);
    if (!call_cpp<setup_message>(c, {{A2, prompt.layout}})) return false;
    wr_word(c, prompt.id_slot, prompt.id);
    if (!call_cpp<print_centered_text>(c, {{A0, prompt.id}, {A4, prompt.text}})) return false;
    const auto timing = select_random_destination(c, c->r[A13]);
    c->r[A6] = timing.delay;
    c->r[A7] = timing.moves;
    return true;
}

int cursor_wake(gsp_t *c)
{
    c->r[A7] = rd_long(c, c->r[A12]);
    c->r[A6] = rd_long(c, c->r[A12] + 32);
    c->r[A12] += 64;
    const auto counter = c->r[A13] + kFlashCounter;
    const auto remaining = rd_word(c, counter) - 1;
    wr_word(c, counter, remaining);
    if (static_cast<int32_t>(remaining) <= 0) {
        wr_word(c, counter, 8);
        const auto delay = c->r[A6], moves = c->r[A7], info = c->r[A9];
        if (!call_cpp<create_process>(c, {{A9, 0x202}, {A1, 0}, {A7, cursor.flash}}, 4)) return 1;
        c->r[A6] = delay;
        c->r[A7] = moves;
        c->r[A9] = info;
    }
    CursorAction action;
    const auto destination = rd_word(c, c->r[A13] + kSelectDestination);
    if (static_cast<int32_t>(destination) >= 0) {
        native::hit(randomTick);
        if (--c->r[A6]) return refresh_cursor(c);
        RandomCursorTiming timing{c->r[A7], c->r[A6]};
        action = step_random_cursor(c, c->r[A11], timing, destination);
        c->r[A6] = timing.delay;
        c->r[A7] = timing.moves;
    } else {
        native::hit(inputAction);
        if (rd_word(c, cursor.timeout)) return confirm(c);
        c->r[A0] = c->r[A10];
        get_start_cur(c);
        if (c->r[A0]) {
            c->r[A0] = c->r[A10];
            get_stick_val_cur(c);
            if ((c->r[A0] & 1) && rd_word(c, c->r[A9] + 0x40) == c->r[A11])
                return begin_random_selection(c) ? refresh_cursor(c) : 1;
        }
        if (static_cast<int32_t>(rd_word(c, cursor.waiting)) <= 0) {
            c->r[A0] = c->r[A10];
            get_but_val_down(c);
            if (c->r[A0]) return confirm(c);
        }
        if (static_cast<int32_t>(--c->r[A6]) > 0) return refresh_cursor(c);
        c->r[A6] = 0;
        c->r[A0] = c->r[A10];
        get_stick_val_down(c);
        action = move_grid_cursor(c->r[A11], c->r[A0]);
    }
    if (action == CursorAction::confirm) return confirm(c);
    if (action == CursorAction::move) return display_selection(c, true);
    return refresh_cursor(c);
}

} // namespace

int display_initial_selection(gsp_t *c) { return display_selection(c, false); }

bool register_select_cursor(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_bonus_icons(s);
    bind_process_lists(s);
    bind_object_lists(s);
    selection = {s("crouton_pos_table"), s("kp_p1cursor"), s("scramble_table"), s("wrestler_mugs"), s("SELECT::name_tbl")};
    const auto position = s("__blk260#place_cursor");
    const auto erase = s("__blk260#erase_mugshot"), draw = s("__blk260#draw_mugshot"), name = s("__blk260#update_name");
    cursor = {s("PRCSLP"), s("FLASHME"), s("time_out"), s("are_we_waiting_f"),
              s("player_pal_pref"), s("which_player"), s("call_wrestler_name"), s("active_flag"), s("PCNT"),
              s("SELECT::__blk260.waitloop.wake"), s("SELECT::__blk260.p1c.wake"), s("SELECT::__blk260.flashloop.wake"),
              s("SELECT::__blk260.lp.wake"), s("UTIL::FLASHME.wake"), s("SUCIDE")};
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> display[] = {
        {cursor.flash, start_color_flash}, {cursor.color_wake, finish_color_flash},
        {cursor.input_wake, cursor_wake}, {cursor.sync_wake, start_pick_flash}, {cursor.flash_wake, end_pick_flash},
        {cursor.picked_wake, [](gsp_t *c){ place_cursor(c); return hold_pick(c); }},
        {position, [](gsp_t *c){ place_cursor(c); return returns(c); }},
        {name, [](gsp_t *c){ return update_name(c) ? returns(c) : 1; }},
        {erase, [](gsp_t *c){ return erase_mugshot(c) ? returns(c) : 1; }},
        {draw, [](gsp_t *c){ return draw_mugshot(c) ? returns(c) : 1; }}
    };
    for (auto [addr, fn] : display) {
        if (!register_native_entry(addr, fn, "select: cursor display")) {
            error = "cannot register wrestler select display";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

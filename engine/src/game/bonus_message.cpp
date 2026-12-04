// LIFEBAR.ASM slides bonus announcements and their optional digits together on each side of the ring.
#include "game/lifebar.h"
#include "game/decimal.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace I = eq::sys;
constexpr uint32_t margin = 25, slide_ticks = 24;
constexpr uint32_t message_control = I::DMAWNZ | D::M_3D | D::M_SCRNREL;
struct {
    uint32_t flags, damage, combo, wide_combo, wind_image, ones, tens, blue, red;
    uint32_t wind_process, wind_script, wind_return, wind_wake;
    uint32_t sleep, die, enter_wake, hold_wake, exit_wake;
    std::array<uint32_t, 4> create_return, delete_return;
} message;
native::Probe start("SPECIAL_MESSAGE: start"), digits("SPECIAL_MESSAGE: bonus digits"), tens("SPECIAL_MESSAGE: tens"),
    left("SPECIAL_MESSAGE: left plate"), right("SPECIAL_MESSAGE: right plate"), wind("SPECIAL_MESSAGE: second wind"),
    in("MOVE_IT_ON: a tick"), out("MOVE_IT_OFF: a tick"), hold("SPECIAL_MESSAGE: hold"), done("SPECIAL_MESSAGE: removal"),
    wind_cycle("second wind: animate"), wind_pause("second wind: pause"), wind_done("second wind: finished");

void save_local(gsp_t *c, uint32_t value)
{
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, value);
}
uint32_t restore_local(gsp_t *c)
{
    const auto value = gsp_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    set_result_flags(c, value);
    return value;
}

void set_message_flag(gsp_t *c, uint32_t value)
{
    c->r[A0] = value;
    c->r[A1] = gsp_add(c, (~c->r[A9] & 1u) * 16, message.flags, 0);
    gsp_st(c, c->r[A1], 0, value);
}

// BEGINOBJ can log the address of its caller. The saved group differs between the text and each digit.
bool create_part(gsp_t *c, unsigned part, std::initializer_list<int> saved)
{
    for (int reg : saved) gsp_push(c, c->r[reg]);
    gsp_push(c, message.create_return[part]);
    if (!begin_object(c)) return false;
    gsp_pop(c);
    for (auto it = saved.end(); it != saved.begin();) c->r[*--it] = gsp_pop(c);
    return true;
}

int wind_repeat(gsp_t *c)
{
    native::hit(wind_cycle);
    save_local(c, c->r[A9]);
    c->r[A1] = message.wind_script;
    { Frame frame(c); if (!setup_crowd_animation(c, message.wind_script)) return 1; }
    gsp_add(c, message.wind_return - 0x60, 0x60, 0);
    return start_crowd_animation(c, message.wind_return);
}

int wind_start(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = rd_word(c, r[A8] + D::OCTRL);
    set_result_flags(c, r[A1]);
    r[A1] &= ~D::M_FLIPH;
    c->z = r[A1] == 0;
    gsp_st(c, r[A8] + D::OCTRL, 0, r[A1]);
    r[A9] = 3;
    return wind_repeat(c);
}

int wind_wake(gsp_t *c)
{
    c->r[A9] = restore_local(c) - 1;
    if (c->r[A9]) return wind_repeat(c);
    native::hit(wind_done);
    return die(c, message.die);
}

int move_group(gsp_t *c, bool entering)
{
    auto &r = c->r;
    native::hit(entering ? in : out);
    const auto target = r[A13] + eq::mproc::PDATA + (entering ? 0x100 : 0x120);
    r[A0] = gsp_ld(c, target, 1);
    set_result_flags(c, r[A0]);
    if (!entering) r[A0] = gsp_sla(c, r[A0], 1);
    if (!call_cpp<move_message_parts>(c)) return 1;
    save_local(c, r[A3]);
    return sleep(c, message.sleep, 1, entering ? message.enter_wake : message.exit_wake);
}

int after_hold(gsp_t *c)
{
    c->r[A3] = slide_ticks;
    set_result_flags(c, slide_ticks);
    return move_group(c, false);
}

int after_move(gsp_t *c, bool entering)
{
    auto &r = c->r;
    r[A3] = restore_local(c) - 1;
    if (r[A3]) return move_group(c, entering);
    if (entering) {
        native::hit(hold);
        set_result_flags(c, 50);
        return sleep(c, message.sleep, 50, message.hold_wake);
    }
    native::hit(done);
    for (int reg = A8; reg <= A11; ++reg) {
        r[A8] = r[reg];
        if (reg != A8) set_result_flags(c, r[A8]);
        if (reg >= A10 && !r[A8]) continue;
        gsp_push(c, message.delete_return[reg - A8]);
        if (!delete_object(c, r[A8])) return 1;
        gsp_pop(c);
    }
    r[A9] = restore_local(c);
    { Frame frame(c); set_message_flag(c, 0); }
    return die(c, message.die);
}

bool make_digits(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = message.tens;
    if (r[A2] != message.damage && r[A2] != message.combo) {
        r[A14] = message.ones;
        if (r[A2] != message.wide_combo) return true;
    }
    native::hit(digits);
    r[A10] = gsp_add(c, (r[A10] & 15) * 32, r[A14], 0);
    r[A2] = gsp_ld(c, r[A10], 1);
    set_result_flags(c, r[A2]);
    if (!create_part(c, 1, {A0,A1,A3,A4,A5,A6,A7,A11})) return false;
    r[A10] = r[A8];
    r[A7] = gsp_sll(c, r[A11], 28);
    if (!r[A7]) return true;
    native::hit(tens);
    r[A7] = gsp_add(c, r[A7] >> 23, message.tens, 0);
    r[A2] = gsp_ld(c, r[A7], 1); r[A7] = 0;
    for (int reg : {A0,A1,A5,A6,A7}) gsp_push(c, r[reg]);
    if (!gsp_sub(c, r[A11], 1, 0)) r[A0] = gsp_add(c, r[A0], 4u << 16, 0);
    if (!create_part(c, 2, {})) return false;
    for (int reg : {A7,A6,A5,A1,A0}) r[reg] = gsp_pop(c);
    r[A11] = r[A8];
    return true;
}

int start_message(gsp_t *c)
{
    auto &r = c->r;
    native::hit(start);
    { Frame frame(c); set_message_flag(c, 1); }
    save_local(c, r[A9]);
    r[A9] = gsp_srl(c, gsp_sll(c, ~r[A9], 31), 31);
    r[A0] = 0x10; // Whoosh sound.
    set_result_flags(c, r[A0]);
    if (!call_cpp<play_sound_effect>(c)) return 1;

    // SPECIAL_MESSAGE keeps the requested Z in B5 across object allocation and nested calls.
    r[B0 + 5] = r[A11]; r[A11] = 0;
    r[A2] = r[A8]; r[A3] = rd_word(c, r[A2] + I::ISIZEX);
    if (r[A2] == message.damage || r[A2] == message.combo) {
        r[A3] += 19;
        c->c = 0;
        set_result_flags(c, r[A0] = pack_decimal(r[A10]));
        r[A10] = r[A0]; r[A11] = r[A10] >> 4;
        if (r[A11]) {
            r[A2] = message.wide_combo;
            r[A3] += r[A11] == 1 ? 17 : 21;
        }
    }
    r[A3] += 2 * margin;
    r[A9] = gsp_sub(c, r[A9], 1, 0);
    if (!r[A9]) {
        native::hit(left);
        r[A5] = eq::game::TYPE_MESS1;
        r[A0] = margin - r[A3]; r[A7] = margin << 16;
    } else {
        native::hit(right);
        r[A5] = eq::game::TYPE_MESS2;
        r[A0] = 410; r[A7] = (410 - r[A3]) << 16;
    }
    r[A0] <<= 16;
    const auto data = r[A13] + eq::mproc::PDATA;
    gsp_st(c, data + 0x120, 1, r[A0]);
    gsp_st(c, data + 0x100, 1, r[A7]);
    r[A1] = 234u << 16;
    r[A3] = gsp_add(c, r[B0 + 5], 1, 0);
    r[A4] = message_control; set_result_flags(c, r[A4]);
    r[A6] = r[A7] = 0; c->z = 1;

    constexpr std::array<int, 10> label_saved{A0,A1,A2,A3,A4,A5,A6,A7,A9,A10};
    for (int reg : label_saved) gsp_push(c, r[reg]);
    if (!create_part(c, 0, {})) return 1;
    r[A0] = gsp_ld(c, r[A8] + D::OIMG, 1);
    if (!gsp_sub(c, r[A0], message.wind_image, 0)) {
        native::hit(wind);
        set_result_flags(c, message.wind_process);
        if (!create(c, 0, message.wind_process)) return 1;
    }
    for (auto it = label_saved.rbegin(); it != label_saved.rend(); ++it) r[*it] = gsp_pop(c);
    save_register(c, r[A8]);
    if (!make_digits(c)) return 1;

    r[A2] = rd_word(c, r[A8] + D::OSIZEX);
    r[A3] = 395 - r[A2] - margin;
    r[A0] = gsp_sub(c, r[A0] << 16, r[A3], 0);
    r[A2] = message.blue; r[A4] = message_control | D::M_FLIPH;
    if (r[A9]) {
        r[A4] = message_control; r[A2] = message.red;
        r[A0] = gsp_sub(c, gsp_ld(c, r[A8] + D::OXVAL, 1), margin << 16, 0);
    }
    r[A3] = r[B0 + 5]; set_result_flags(c, r[A3]);
    if (!create_part(c, 3, {})) return 1;
    r[A9] = r[A8]; r[A8] = restore_register(c);
    r[A3] = slide_ticks;
    return move_group(c, true);
}
}

bool resume_second_wind(gsp_t *c, uint32_t parent)
{
    if (parent != message.wind_return || !gsp_native_find(message.wind_process)) return false;
    native::hit(wind_pause);
    sleep(c, message.sleep, 2, message.wind_wake);
    return true;
}

bool register_bonus_message(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s); bind_process_lists(s); bind_sound_effects(s);
    message = {s("MESSAGE_FLAGS"), s("xDAMAGE"), s("HITCOMBO"), s("HITCOMBO2"), s("SECWND09"),
               s("WHICH_BONUS_1"), s("WHICH_BONUS_2"), s("MVEBAR_B"), s("MVEBAR_R"),
               s("flash_2ndwind"), s("wind_anim"), s("LIFEBAR::__blk233#flsh.after_anim_crowd"),
               s("LIFEBAR::__blk233.flsh.wake"), s("PRCSLP"), s("SUCIDE"), s("LIFEBAR::MOVE_IT_ON.wake1"),
               s("LIFEBAR::MOVE_IT_ON.wake2"), s("LIFEBAR::MOVE_IT_OFF.wake"),
               {s("LIFEBAR::WE_SET_XPOS.after_beginobj"), s("LIFEBAR::WE_HAVE_NUMBERS.after_beginobj"),
                s("LIFEBAR::NO_REPOS_THIS_NUM.after_beginobj"), s("LIFEBAR::BAR_SET.after_beginobj")},
               {s("LIFEBAR::MOVE_IT_OFF.after_delobja8.1"), s("LIFEBAR::MOVE_IT_OFF.after_delobja8.2"),
                s("LIFEBAR::MOVE_IT_OFF.after_delobja8.3"), s("LIFEBAR::NO_A10_3.after_delobja8")}};
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {s("SPECIAL_MESSAGE"), start_message}, {message.wind_process, wind_start}, {message.wind_wake, wind_wake},
        {message.enter_wake, [](gsp_t *c){ return after_move(c, true); }}, {message.hold_wake, after_hold},
        {message.exit_wake, [](gsp_t *c){ return after_move(c, false); }}
    };
    if (!error.empty()) return false;
    for (const auto &[address, entry] : entries)
        if (!gsp_native_register_entry(address, entry, "bonus message")) { error = "cannot register bonus message"; return false; }
    return true;
}
}

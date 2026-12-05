// AWARD.ASM: tell a surviving human to pin the losing team.
#include "game/fighter_motion.h"
#include "game/sound_effects.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
namespace D = eq::display;
struct {
    uint32_t rumble, remaining, wrestlers, objects, panel, text, blue, red, pins[2];
    uint32_t flash, enter_wake, hold_wake, leave_wake, sleep, die, flash_script, after_animation;
} prompt;
native::Probe remain("pin prompt: opponents remaining"), duplicate("pin prompt: already present"),
              no_winner("pin prompt: no eligible winner"), no_loser("pin prompt: no eligible loser"),
              announce("pin prompt: announce"), moving_in("pin prompt: slide in"), flashing("pin prompt: flash"),
              moving_out("pin prompt: slide out"), cleared("pin prompt: remove both objects");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

void save_step(gsp_t *c)
{
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], c->r[A0]);
}

void restore_step(gsp_t *c)
{
    c->r[A0] = observed(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
}

uint32_t next_wrestler(gsp_t *c)
{
    c->r[A2] = observed(c, wrestler_at_slot(c, c->r[A0]));
    c->r[A0] += 32;
    return c->r[A2];
}

bool eligible_winner(gsp_t *c)
{
    c->r[A0] = prompt.wrestlers;
    for (c->r[A1] = 2; c->r[A1]; --c->r[A1]) {
        const auto p = next_wrestler(c);
        if (!p) continue;
        c->r[A14] = fighter_word(c, p, FighterWord::team);
        if (!gsp_sub(c, c->r[A14], c->r[A9], 0)) continue;
        c->r[A14] = fighter_word(c, p, FighterWord::mode);
        if (!gsp_sub(c, c->r[A14], P::MODE_DEAD, 0)) continue;
        c->r[A14] = observed(c, fighter_word(c, p, FighterWord::ring_level));
        if (!c->r[A14]) {
            c->r[A8] = p;
            return true;
        }
    }
    native::hit(no_winner);
    return false;
}

bool team_can_be_pinned(gsp_t *c)
{
    c->r[A0] = prompt.wrestlers;
    c->r[A10] = 0;
    for (c->r[A1] = G::NUM_WRES; c->r[A1]; --c->r[A1]) {
        const auto p = next_wrestler(c);
        if (!p) continue;
        c->r[A14] = fighter_word(c, p, FighterWord::team);
        if (gsp_sub(c, c->r[A14], c->r[A9], 0)) continue;
        c->r[A14] = observed(c, fighter_word(c, p, FighterWord::ring_level));
        if (c->r[A14]) continue;
        c->r[A14] = fighter_word(c, p, FighterWord::mode);
        if (gsp_sub(c, c->r[A14], P::MODE_DEAD, 0)) return false;
        c->r[A14] = observed(c, rd_long(c, p + P::STATUS_FLAGS));
        c->z = !(c->r[A14] & (1u << P::B_ZOMBIE));
        if (!c->z) return false;
        c->r[A10] = gsp_add(c, c->r[A10], 1, 0);
    }
    return observed(c, c->r[A10]) != 0;
}

bool draw_prompt(gsp_t *c)
{
    const bool right = fighter_word(c, c->r[A8], FighterWord::team) != 0;
    const auto count = prompt.pins[right];
    wr_word(c, count, gsp_add(c, rd_word(c, count), 1, 0));
    c->r[A9] = prompt.objects;
    c->r[A0] = (right ? 500u : 0u - 100) << 16;
    c->r[A1] = 128u << 16;
    c->r[A2] = prompt.panel;
    c->r[A3] = 0x1800;
    c->r[A4] = eq::sys::DMAWNZ | D::M_3D | D::M_SCRNREL;
    c->r[A5] = G::TYPPINHIM;
    c->r[A6] = c->r[A7] = 0;
    c->r[A10] = right ? 400 : 0;
    c->r[A11] = right ? 0u - 5 : 5;
    c->r[B0] = right ? prompt.red : prompt.blue;
    c->r[B0+6] = (right ? 449u : 0u - 50) << 16; // B6 holds the text position across BEGINOBJP.
    gsp_push(c, c->r[A0]);
    gsp_push(c, c->r[A1]);
    if (!call_cpp<begin_palette_object>(c)) return false;
    c->r[A1] = gsp_pop(c);
    c->r[A0] = gsp_pop(c);
    wr_long(c, c->r[A9], c->r[A8]);
    c->r[A3] = 0x1810;
    c->r[A0] = c->r[B0+6];
    c->r[A2] = prompt.text;
    if (!call_cpp<begin_object>(c)) return false;
    wr_long(c, c->r[A9] + 32, c->r[A8]);
    c->r[A0] = observed(c, c->r[A11]);
    return true;
}

int slide(gsp_t *c, bool enter)
{
    const auto pair = c->r[A9];
    c->r[A8] = rd_long(c, pair);
    c->r[A11] = rd_word(c, c->r[A8] + D::OXPOS);
    if (enter) {
        if (!gsp_sub(c, c->r[A11], c->r[A10], 0)) {
            native::hit(flashing);
            save_step(c);
            if (!create(c, G::PINHIM_ANIM_PID, prompt.flash)) return 1;
            save_step(c);
            return sleep(c, prompt.sleep, observed(c, 2 * D::TSEC), prompt.hold_wake);
        }
        native::hit(moving_in);
    } else {
        gsp_sub(c, c->r[A11], 0u - 107, 0);
        bool outside = c->n ^ c->v;
        if (!outside) {
            gsp_sub(c, c->r[A11], 500, 0);
            outside = !(c->n ^ c->v) && !c->z;
        }
        if (outside) {
            native::hit(cleared);
            for (auto offset : {0u,32u}) {
                const auto object = observed(c, rd_long(c, pair + offset));
                if (!remove_foreground_object(c, object)) return 1;
            }
            return die(c, prompt.die);
        }
        native::hit(moving_out);
    }
    for (auto offset : {0u,32u}) {
        c->r[A8] = rd_long(c, pair + offset);
        const auto position = c->r[A8] + D::OXPOS;
        const auto x = rd_word(c, position);
        c->r[A11] = enter ? gsp_add(c, x, c->r[A0], 0) : gsp_sub(c, x, c->r[A0], 0);
        wr_word(c, position, c->r[A11]);
    }
    save_step(c);
    return sleep(c, prompt.sleep, 1, enter ? prompt.enter_wake : prompt.leave_wake);
}

int end_flash(gsp_t *c)
{
    restore_step(c); // child process pointer
    if (!call_cpp<remove_process>(c)) return 1;
    restore_step(c); // signed velocity
    return slide(c, false);
}

native::Probe flash_cycle("pin flash: start animation"), flash_end("pin flash: complete");

int play_flash(gsp_t *c)
{
    native::hit(flash_cycle);
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], c->r[A9]);
    c->r[A1] = prompt.flash_script;
    {
        Frame frame(c);
        if (!setup_crowd_animation(c, c->r[A1])) return 1;
    }
    observed(c, prompt.after_animation); // ADDI in JSRP, no carry on this ROM address.
    c->c = 0;
    return start_crowd_animation(c, prompt.after_animation);
}

int start_flash(gsp_t *c)
{
    c->r[A8] = rd_long(c, c->r[A9] + 32);
    c->r[A9] = 5;
    return play_flash(c);
}

int start_prompt(gsp_t *c)
{
    c->r[A14] = observed(c, rd_word(c, prompt.rumble));
    bool check_count = c->r[A14] != 0;
    if (!check_count) {
        check_count = eight_on_one(c);
    }
    if (check_count && (c->r[A14] = observed(c, rd_word(c, prompt.remaining)))) {
        native::hit(remain);
        return die(c, prompt.die);
    }
    if (find_other_process(c, G::PINHIM_ANIM_PID, ~0u)) {
        native::hit(duplicate);
        return die(c, prompt.die);
    }
    if (!eligible_winner(c)) return die(c, prompt.die);
    if (!team_can_be_pinned(c)) {
        native::hit(no_loser);
        return die(c, prompt.die);
    }
    native::hit(announce);
    if (!call_cpp<start_pin_commentary>(c)) return 1;
    c->r[A0] = observed(c, 0xbb);
    if (!call_cpp<play_sound_effect>(c) || !draw_prompt(c)) return 1;
    return slide(c, true);
}
} // namespace

bool resume_pin_flash(gsp_t *c, uint32_t parent)
{
    if (!prompt.after_animation || parent != prompt.after_animation) return false;
    c->r[A9] = observed(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
    if (--c->r[A9]) play_flash(c);
    else {
        native::hit(flash_end);
        die(c, prompt.die);
    }
    return true;
}

bool register_pin_prompt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_ladder_match(s);
    bind_object_lists(s);
    bind_pin_commentary(s);
    prompt = {s("royal_rumble"), s("wrestler_count"), s("process_ptrs"),
              s("pin_objects"), s("CHOICBK"), s("PINHIM09"),
              s("DPLT_B_P"), s("DPLT_R_P"), {s("p1pins"),s("p2pins")}, s("__blk325#flash_pin_txt"),
              s("AWARD::__blk325.zin.wake"), s("AWARD::__blk325.zin_done.wake"), s("AWARD::__blk325.zout.wake"),
              s("PRCSLP"), s("SUCIDE"), s("PIN_FLASH_ANIM"), s("AWARD::__blk325#lpa.after_anim_crowd")};
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {s("pin_prompt"), start_prompt}, {prompt.flash, start_flash}, {prompt.hold_wake, end_flash},
        {prompt.enter_wake, [](gsp_t *c){ restore_step(c); return slide(c, true); }},
        {prompt.leave_wake, [](gsp_t *c){ restore_step(c); return slide(c, false); }}
    };
    if (!error.empty()) return false;
    for (auto [addr,fn] : entries) if (!gsp_native_register_entry(addr, fn, "AWARD: pin prompt")) {
        error = "cannot register pin prompt";
        return false;
    }
    return true;
}
} // namespace wwf::game

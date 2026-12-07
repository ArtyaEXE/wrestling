// LIFEBAR.ASM flash_obj: the danger sound and flashing warning at low health.
#include "game/fighter_motion.h"
#include "game/sound_effects.h"
#include "game/sound_port.h"
#include "game/ladder_match.h"
#include "game/lifebar.h"
#include "game/objects.h"
#include "game/palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
struct {
    uint32_t roster, rumble, music, picture, red, white, sleep, die, red_wake, white_wake, after_new, after_delete;
} warning;
native::Probe partner("flash_obj: drone with a teammate"), sound_only("flash_obj: sound only"),
              normal_music("flash_obj: alternate danger music"), end_early("flash_obj: wrestler dead"),
              expired("flash_obj: all twenty flashes");

int remove_warning(gsp_t *c)
{
    push_word(c, warning.after_delete);
    if (!delete_object(c, c->r[A8])) return 1;
    pop_word(c);
    return die(c, warning.die);
}

int check_wrestlers(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = load_wrestler_at_slot(c, warning.roster + r[A10] * 32);
    const auto closest = fighter_target(c, r[A0], TargetField::slot);
    const auto opponent = load_wrestler_at_slot(c, warning.roster + closest * 32);
    r[A14] = fighter_word(c, opponent, FighterWord::mode);
    if (gsp_sub(c, r[A14], P::MODE_DEAD, 0)) {
        r[A0] = fighter_word(c, r[A0], FighterWord::mode);
        if (gsp_sub(c, r[A0], P::MODE_DEAD, 0)) return sleep(c, warning.sleep, 7, warning.red_wake);
    }
    native::hit(end_early);
    return remove_warning(c);
}

int paint_warning(gsp_t *c, bool red)
{
    const auto color = load_palette_color(c, red ? warning.red : warning.white);
    store_field(c, c->r[A8] + eq::display::OPAL, 0, color);
    if (red) return sleep(c, warning.sleep, 4, warning.white_wake);
    if (--c->r[A9]) return check_wrestlers(c);
    native::hit(expired);
    return remove_warning(c);
}

bool drone_has_teammate(gsp_t *c)
{
    auto &r = c->r;
    gsp_sub(c, r[A10], 1, 0);
    if (static_cast<int32_t>(r[A10]) <= 1) return false;
    r[A1] = r[A10];
    { Frame frame(c); get_process_ptr(c); }
    r[A4] = fighter_word(c, r[A0], FighterWord::team);
    r[A1] = warning.roster + 2*32;
    for (r[A2] = eq::game::NUM_WRES-2; r[A2]; --r[A2]) {
        r[A3] = load_wrestler_at_slot(c, r[A1]);
        set_result_flags(c,r[A3]);
        r[A1] += c->fs[1];
        if (!r[A3]) return false;
        if (!gsp_sub(c, r[A3], r[A0], 0)) continue;
        r[A14] = fighter_word(c, r[A3], FighterWord::team);
        if (!gsp_sub(c, r[A14], r[A4], 0)) return true;
    }
    return false;
}

int start_warning(gsp_t *c)
{
    auto &r = c->r;
    if (drone_has_teammate(c)) {
        native::hit(partner);
        return die(c, warning.die);
    }
    arm_comeback(c, r[A10]);
    r[A0] = 0xb9; // danger_snd
    if (!call_cpp<play_sound_effect>(c)) return 1;
    bool final;
    { Frame frame(c); final = eight_on_one(c); }
    if (!final) {
        r[A14] = rd_word(c,warning.rumble);
        set_result_flags(c,r[A14]);
    }
    if (final || r[A14]) {
        native::hit(sound_only);
        return die(c, warning.die);
    }
    uint32_t music = 18;
    r[A14] = rd_word(c, warning.music);
    if (gsp_sub(c, r[A14], 15, 0)) {
        native::hit(normal_music);
        music = 26;
    }
    if (!call_sound_word(c, music)) return 1;
    r[A2] = warning.picture;
    const auto wrestler = load_field(c, r[A13] + eq::mproc::PDATA, 1);
    r[A0] = fighter_word(c, wrestler, FighterWord::team) ? 0xe4u << 16 : 0x85u << 16;
    r[A1] = 0x18u << 16;
    r[A3] = kLifebarNameZ;
    r[A4] = eq::sys::DMAWNZ | eq::display::M_3D | eq::display::M_SCRNREL;
    r[A5] = eq::game::CLSDEAD;
    set_result_flags(c,r[A5]);
    r[A6] = r[A7] = 0; c->z = 1;
    push_word(c, warning.after_new);
    if (!begin_object(c)) return 1;
    pop_word(c);
    r[A9] = 20;
    return check_wrestlers(c);
}
} // namespace

bool register_life_warning(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_sound_effects(s);
    bind_life_data(s);
    bind_ladder_match(s);
    bind_process_ptrs(s);
    bind_object_lists(s);
    warning = {s("process_ptrs"), s("royal_rumble"), s("temp_music"), s("danger"),
               s("WSF_R_P"), s("WSF_W_P"), s("PRCSLP"), s("SUCIDE"), s("LIFEBAR::__blk365.lp.wake1"),
               s("LIFEBAR::__blk365.lp.wake2"), s("LIFEBAR::__blk365#p1.after_beginobj"), s("LIFEBAR::__blk365#deldie.after_delobja8")};
    const auto start = s("flash_obj");
    if (!error.empty()) return false;
    if (!register_native_entry(start,start_warning,"flash_obj") ||
        !register_native_entry(warning.red_wake,[](gsp_t *c){ return paint_warning(c,true); },"flash_obj: red") ||
        !register_native_entry(warning.white_wake,[](gsp_t *c){ return paint_warning(c,false); },"flash_obj: white")) {
        error = "cannot register low health warning";
        return false;
    }
    return true;
}
} // namespace wwf::game

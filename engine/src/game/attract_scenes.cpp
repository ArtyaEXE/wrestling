// WRESTLE, ATTRACT and SPECIAL: screen processes used by attract mode and endings.
#include "game/sound_port.h"
#include "game/background.h"
#include "game/wrestler_sprites.h"
#include "game/cmos.h"
#include "game/sound_effects.h"
#include "game/held_controls.h"
#include "game/high_scores.h"
#include "game/objects.h"
#include "game/match_title.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_special_screens(const Symbols &s);
bool resume_round_button_wait(gsp_t *c, uint32_t parent);
bool resume_dcs_logo(gsp_t *c, uint32_t parent);
namespace {
struct {
    uint32_t draw, slide, loop_sleep, sleep, suicide, x, y, switches, sequence, octopus;
    uint32_t objects, sines, code_wake, text_wake;
} scene;
native::Probe drew("DO_SET_IMAGES: a tick"), slid("MOVE_BACK_OFF_SCREEN: a tick"),
              sampled("ending: secret button code: a tick"), matched("ending: secret button code: the next button"),
              finished("ending: secret button code: entered");

struct { uint32_t wake, suppression, saved, after; } button_wait;
native::Probe polling("wait_on_butn: a tick"), button("wait_on_butn: pressed"),
              fallback("wait_on_butn: invalid volume"), timeout("wait_on_butn: timed out");

int wait_for_button(gsp_t *c)
{
    native::hit(polling);
    return sleep(c, scene.sleep, 1, button_wait.wake);
}

int check_button(gsp_t *c)
{
    poll_held_controls(c);
    if (c->z) {
        if (--c->r[A10]) return wait_for_button(c);
        native::hit(timeout);
    } else {
        native::hit(button);
        wr_word(c, button_wait.saved, rd_word(c, button_wait.suppression));
        wr_word(c, button_wait.suppression, 0);
        c->r[A0] = eq::audit::ADJVOLUME;
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
        if (!call_cpp<read_adjustment>(c)) return 1;
        auto volume = c->r[A0];
        gsp_sub(c, volume, 0, 0);
        if (!(c->n ^ c->v)) gsp_sub(c, volume, 255, 0);
        if (volume > 255) {
            native::hit(fallback);
            c->r[A0] = 28;
            GSP_NZ(c, c->r[A0]);
            c->v = 0;
        }
        if (!call_cpp<set_master_volume>(c)) return 1;
        c->r[A0] = 0xb6;
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
        if (!call_cpp<play_sound_effect>(c)) return 1;
        c->r[A0] = rd_word(c, button_wait.saved);
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
        wr_word(c, button_wait.suppression, c->r[A0]);
    }
    const auto parent = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = button_wait.after; // RETP leaves the following instruction in A7.
    if (!resume_dcs_logo(c, parent) && !resume_score_button_wait(c, parent) &&
        !resume_round_button_wait(c, parent) && !resume_match_button_wait(c, parent)) c->pc = parent;
    return 1;
}

int draw_wrestlers(gsp_t *c)
{
    native::hit(drew);
    if (!call_cpp<layout_wrestler_sprites>(c)) return 1;
    return sleep(c, LoopSleep{scene.loop_sleep}, 1, scene.draw);
}

int slide_background(gsp_t *c)
{
    native::hit(slid);
    wr_long(c, scene.x, rd_long(c, scene.x) - (2u << 16));
    wr_long(c, scene.y, rd_long(c, scene.y) + (2u << 16));
    if (!call_cpp<update_main_background>(c)) return 1;
    return sleep(c, LoopSleep{scene.loop_sleep}, 1, scene.slide);
}

int wait_for_code(gsp_t *c) { return sleep(c, scene.sleep, 1, scene.code_wake); }

int start_code(gsp_t *c)
{
    c->r[A10] = 0;
    c->r[A9] = scene.sequence;
    return wait_for_code(c);
}

int check_code(gsp_t *c)
{
    native::hit(sampled);
    const auto buttons = native::in_word(c, native::kInSwitch, rd_long(c, scene.switches)) & 0xffffu;
    if (buttons == 0xffff) c->r[A11] = 0;
    else if (!c->r[A11]) {
        c->r[A11] = 1;
        if (gsp_rd(c, c->r[A9], 16) != buttons) c->r[A9] = scene.sequence;
        else {
            native::hit(matched);
            c->r[A9] += 16;
            if (!rd_word(c, c->r[A9])) {
                native::hit(finished);
                wr_word(c, scene.octopus, 1);
                return die(c, scene.suicide);
            }
        }
    }
    return wait_for_code(c);
}

constexpr uint32_t kTextList = eq::mproc::PDATA + 32, kTextCenterY = 112;
native::Probe rotated("ROTATE_TEXT: a step"), lowerHalf("ROTATE_TEXT: lower half"),
              scaleCapped("ROTATE_TEXT: scale capped"), glyphFound("FIND_ALL_TEXT: matching glyph"),
              glyphPlaced("PUT_IN_SCALE_AND_YPOS: glyph");

int make_text_move(gsp_t *c)
{
    auto dest = c->r[A13] + kTextList;
    for (auto glyph = rd_long(c, scene.objects); glyph; glyph = rd_long(c, glyph)) {
        if (rd_word(c, glyph + eq::display::OID) != c->r[A10]) continue;
        native::hit(glyphFound);
        wr_long(c, dest, glyph);
        dest += 32;
        wr_word(c, glyph + eq::display::OMISC, rd_word(c, glyph + eq::display::OXPOS) - 200);
    }
    wr_long(c, dest, 0);
    return sleep(c, scene.sleep, 2, scene.text_wake);
}

int rotate_step(gsp_t *c)
{
    native::hit(rotated);
    const auto angle = c->r[A9];
    const auto sine = (0u - rd_word(c, scene.sines + angle * 16)) & 255;
    auto y = (kTextCenterY * sine) >> 8;
    if (static_cast<int32_t>(angle) >= 90) {
        native::hit(lowerHalf);
        y = 2 * kTextCenterY - y;
    }
    auto sy = sine ? 0x10000u / sine : 0x10000u;
    if (sy >= 0xb00) {
        native::hit(scaleCapped);
        sy = 0xb00;
    }
    const auto sx = (sy - 0x100u) / 24 + 0x100u;
    for (auto slot = c->r[A13] + kTextList; auto glyph = rd_long(c, slot); slot += 32) {
        native::hit(glyphPlaced);
        wr_word(c, glyph + eq::display::OYPOS, y + 10);
        wr_word(c, glyph + eq::display::OSCALE + 16, sy);
        wr_word(c, glyph + eq::display::OSCALE, sx);
        const auto scaled = rd_word(c, glyph + eq::display::OMISC) * (0x10000u / sx);
        wr_word(c, glyph + eq::display::OXPOS, (scaled >> 8) + 200);
    }
    c->r[A8] = 0; // End of the glyph list, saved by PRCSLP.
    if (static_cast<int32_t>(--c->r[A9]) >= 0) return sleep(c, scene.sleep, 2, scene.text_wake);
    delete_objects_by_id(c, c->r[A10]);
    return die(c, scene.suicide);
}
} // namespace

int start_attract_button_wait(gsp_t *c, uint32_t parent)
{
    push_process_return(c, parent);
    return wait_for_button(c);
}

bool register_attract_scenes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_port(s);
    bind_background_scene(s);
    bind_wrestler_sprites(s);
    bind_sound_effects(s);
    bind_object_lists(s);
    bind_held_controls(s);
    button_wait = {s("ATTRACT::__blk215.lp.wake"), s("SOUNDSUP"), s("TEMP"),
                   s("DCS_LOGO")};
    scene = {s("WRESTLE::DO_SET_IMAGES.wake"), s("ATTRACT::MOVE_BACK_OFF_SCREEN.wake"),
             s("PRCLSP"), s("PRCSLP"), s("SUCIDE"), s("WORLDTLX"), s("WORLDTLY"), s("_switch_addr"), s("butn_lst"),
             s("octopus2"), s("OBJLST"), s("SIN_TABLE"), s("SPECIAL::__blk1141.lp.wake"),
             s("SPECIAL::ROTATE_TEXT.wake")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("wait_on_butn"), wait_for_button}, {button_wait.wake, check_button},
        {scene.draw, draw_wrestlers}, {scene.slide, slide_background}, {s("ck_octopus2"), start_code},
        {scene.code_wake, check_code}, {s("MAKE_TEXT_MOVE"), make_text_move}, {scene.text_wake, rotate_step}
    };
    if (!error.empty() || !register_special_screens(s)) return false;
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register_entry(addr, fn, "attract screen process")) {
            error = "cannot register attract screen process";
            return false;
        }
    return true;
}
} // namespace wwf::game

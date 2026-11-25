// Display and input processes used by the attract sequences and endings.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t draw, slide, images, background, loop_sleep, sleep, suicide, x, y, switches, sequence, octopus;
    uint32_t objects, sines, text_scale, text_place, delete_text;
} scene;
constexpr uint32_t kDrew = 0xff8261e0u, kSlid = 0xff8d26b0u, kCodeWait = 0xff8730c0u, kCodeWake = 0xff873100u;
native::Probe drew("DO_SET_IMAGES: a tick"), slid("MOVE_BACK_OFF_SCREEN: a tick"),
              sampled("ending: secret button code: a tick"), matched("ending: secret button code: the next button"),
              finished("ending: secret button code: entered");

int draw_wrestlers(gsp_t *c)
{
    native::hit(drew);
    return native::call_original(c, scene.images, kDrew);
}

int slide_background(gsp_t *c)
{
    native::hit(slid);
    gsp_st(c, scene.x, 1, rd_long(c, scene.x) - (2u << 16));
    c->r[A0] = gsp_add(c, rd_long(c, scene.y), 2u << 16, 0);
    gsp_st(c, scene.y, 1, c->r[A0]);
    return native::call_original(c, scene.background, kSlid);
}

int next_display_tick(gsp_t *c, uint32_t wake)
{
    c->r[A0] = 1;
    c->r[A7] = native::mov(c, wake);
    return native::continue_original(c, scene.loop_sleep);
}

int wait_for_code(gsp_t *c) { return sleep(c, scene.sleep, 1, kCodeWake); }

int start_code(gsp_t *c)
{
    c->r[A10] = 0;
    c->r[A9] = native::mov(c, scene.sequence);
    return wait_for_code(c);
}

int check_code(gsp_t *c)
{
    native::hit(sampled);
    const auto port = rd_long(c, scene.switches);
    c->r[A0] = gsp_zext(native::in_word(c, native::kInSwitch, port), c->fs[0]);
    if (gsp_sub(c, c->r[A0], 0xffff, 0) == 0) {
        c->r[A11] = 0;
        return wait_for_code(c);
    }
    if (native::mov(c, c->r[A11])) return wait_for_code(c);

    c->r[A11] = gsp_add(c, c->r[A11], 1, 0);
    c->r[A1] = gsp_zext(rd_word(c, c->r[A9]), c->fs[0]);
    if (gsp_sub(c, c->r[A1], c->r[A0], 0) != 0) {
        c->r[A9] = native::mov(c, scene.sequence);
        return wait_for_code(c);
    }
    native::hit(matched);
    c->r[A9] = gsp_add(c, c->r[A9], 16, 0);
    c->r[A0] = native::mov_ld(c, c->r[A9], 0);
    if (c->r[A0]) return wait_for_code(c);

    native::hit(finished);
    c->r[A0] = 1;
    gsp_st(c, scene.octopus, 0, c->r[A0]);
    return die(c, scene.suicide);
}
constexpr uint32_t kTextWake = 0xff871ed0u, kTextScaled = 0xff871ef0u, kTextPlaced = 0xff871f10u, kTextDeleted = 0xff871f70u;
constexpr uint32_t kTextList = eq::mproc::PDATA + 32, kTextCenterY = 112;
native::Probe rotated("ROTATE_TEXT: a step"), lowerHalf("ROTATE_TEXT: lower half"), scaleCapped("ROTATE_TEXT: scale capped"),
              glyphFound("FIND_ALL_TEXT: matching glyph"), glyphPlaced("PUT_IN_SCALE_AND_YPOS: glyph");

int find_text(gsp_t *c)
{
    auto &r = c->r;
    r[A2] = gsp_add(c, r[A13], kTextList, 0);
    r[A14] = scene.objects;
    while ((r[A14] = native::mov_ld(c, r[A14], 1)) != 0) {
        r[A1] = rd_word(c, r[A14] + eq::display::OID);
        if (gsp_sub(c, r[A1], r[A10], 0) != 0) continue;
        native::hit(glyphFound);
        gsp_st(c, r[A2], 1, r[A14]);
        r[A2] += c->fs[1];
        r[A1] = gsp_sub(c, rd_word(c, r[A14] + eq::display::OXPOS), 200, 0);
        gsp_st(c, r[A14] + eq::display::OMISC, 0, r[A1]);
    }
    gsp_st(c, r[A2], 1, 0);
    return returns(c);
}

int text_scale(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = scene.sines + r[A9] * 16;
    const auto sine = (0u - rd_word(c, r[A14])) & 255u;
    r[A1] = (kTextCenterY * sine) >> 8;
    if (static_cast<int32_t>(r[A9]) >= 90) {
        native::hit(lowerHalf);
        r[A0] = kTextCenterY - r[A1];
        r[A1] = kTextCenterY + r[A0];
    }
    r[A1] += 10;
    // At zero the original DIVU retains the dividend, which reaches the scale cap.
    r[A3] = sine ? 0x10000u / sine : 0x10000u;
    if (r[A3] >= 0xb00) {
        native::hit(scaleCapped);
        r[A3] = 0xb00;
    }
    r[A7] = 24;
    r[A5] = gsp_add(c, (r[A3] - 0x100u) / r[A7], 0x100, 0);
    r[A4] = native::mov(c, r[A5]);
    return returns(c);
}

int place_text(gsp_t *c)
{
    auto &r = c->r;
    r[A2] = gsp_add(c, r[A13], kTextList, 0);
    for (;;) {
        r[A8] = native::mov_ld(c, r[A2], 1);
        r[A2] += c->fs[1];
        if (!r[A8]) return returns(c);
        native::hit(glyphPlaced);
        gsp_st(c, r[A8] + eq::display::OYPOS, 0, r[A1]);
        gsp_st(c, r[A8] + eq::display::OSCALE + 16, 0, r[A3]);
        gsp_st(c, r[A8] + eq::display::OSCALE, 0, r[A4]);
        const auto offset = rd_word(c, r[A8] + eq::display::OMISC);
        r[A5] = r[A4] ? 0x10000u / r[A4] : 0x10000u;
        const auto scaled = offset * gsp_zext(r[A5], c->fs[1]);
        r[A7] = gsp_add(c, scaled >> 8, 200, 0);
        gsp_st(c, r[A8] + eq::display::OXPOS, 0, r[A7]);
    }
}

int rotate_text(gsp_t *c)
{
    c->r[A0] = native::mov(c, 2);
    return sleep(c, scene.sleep, c->r[A0], kTextWake);
}

int rotate_step(gsp_t *c)
{
    native::hit(rotated);
    return native::call_original(c, scene.text_scale, kTextScaled);
}

int after_text_placement(gsp_t *c)
{
    c->r[A9] = gsp_sub(c, c->r[A9], 1, 0);
    if (!c->n) return rotate_text(c);
    c->r[A0] = native::mov(c, c->r[A10]);
    return native::call_original(c, scene.delete_text, kTextDeleted);
}

} // namespace

bool register_attract_scenes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    scene = {s("DO_SET_IMAGES"), s("MOVE_BACK_OFF_SCREEN"), s("set_images"), s("BGND_UD1"), s("PRCLSP"), s("PRCSLP"),
             s("SUCIDE"), s("WORLDTLX"), s("WORLDTLY"), s("_switch_addr"), s("butn_lst"), s("octopus2"),
             s("OBJLST"), s("SIN_TABLE"), s("WORK_OUT_LINE_Y_AND_SCALE"), s("PUT_IN_SCALE_AND_YPOS"), s("obj_del1c")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {scene.draw, draw_wrestlers, "DO_SET_IMAGES"}, {kDrew, [](gsp_t *c){ return next_display_tick(c, scene.draw); }, "DO_SET_IMAGES: sleep"},
        {scene.slide, slide_background, "MOVE_BACK_OFF_SCREEN"}, {kSlid, [](gsp_t *c){ return next_display_tick(c, scene.slide); }, "MOVE_BACK_OFF_SCREEN: sleep"},
        {s("ck_octopus2"), start_code, "ck_octopus2"}, {kCodeWait, wait_for_code, "ck_octopus2: wait"},
        {kCodeWake, check_code, "ck_octopus2: check input"},
        {s("FIND_ALL_TEXT"), find_text, "FIND_ALL_TEXT"}, {scene.text_scale, text_scale, "WORK_OUT_LINE_Y_AND_SCALE"},
        {scene.text_place, place_text, "PUT_IN_SCALE_AND_YPOS"}, {s("ROTATE_TEXT"), rotate_text, "ROTATE_TEXT"},
        {kTextWake, rotate_step, "ROTATE_TEXT: step"},
        {kTextScaled, [](gsp_t *c){ return native::call_original(c, scene.text_place, kTextPlaced); }, "ROTATE_TEXT: place glyphs"},
        {kTextPlaced, after_text_placement, "ROTATE_TEXT: next angle"},
        {kTextDeleted, [](gsp_t *c){ return die(c, scene.suicide); }, "ROTATE_TEXT: finished"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

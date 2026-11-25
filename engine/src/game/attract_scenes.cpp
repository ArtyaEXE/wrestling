// Display and input processes used by the attract sequences and endings.
#include "game/game.h"

namespace wwf::game {
namespace {
struct {
    uint32_t draw, slide, images, background, loop_sleep, sleep, suicide, x, y, switches, sequence, octopus;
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
} // namespace

bool register_attract_scenes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    scene = {s("DO_SET_IMAGES"), s("MOVE_BACK_OFF_SCREEN"), s("set_images"), s("BGND_UD1"), s("PRCLSP"), s("PRCSLP"),
             s("SUCIDE"), s("WORLDTLX"), s("WORLDTLY"), s("_switch_addr"), s("butn_lst"), s("octopus2")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {scene.draw, draw_wrestlers, "DO_SET_IMAGES"}, {kDrew, [](gsp_t *c){ return next_display_tick(c, scene.draw); }, "DO_SET_IMAGES: sleep"},
        {scene.slide, slide_background, "MOVE_BACK_OFF_SCREEN"}, {kSlid, [](gsp_t *c){ return next_display_tick(c, scene.slide); }, "MOVE_BACK_OFF_SCREEN: sleep"},
        {s("ck_octopus2"), start_code, "ck_octopus2"}, {kCodeWait, wait_for_code, "ck_octopus2: wait"},
        {kCodeWake, check_code, "ck_octopus2: check input"}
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

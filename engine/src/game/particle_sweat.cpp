// SPECIAL.ASM: spray and sweat emitted by a wrestler's hit animations.
#include "game/mproc.h"
#include "game/objects.h"
#include "game/particles.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace W = eq::plyr;
namespace D = eq::display;
struct {
    uint32_t reduce, disabled, opponents, chance, glob, blood, blood_glob, sprite, palette, palette_get;
    uint32_t effects, arm_offsets, arm_blood, reverse_spray, cough, spit, rolling, wake, sleeper, end;
} spray;
native::Probe blocked("CREATE_SWEAT: rejected"), made("CREATE_SWEAT: spray emitted"),
              blood("BROKEN_ARM_BLOOD: emitted"), tick("sweat: a tick"), ended("sweat: removed");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

bool effects_disabled(gsp_t *c)
{
    for (auto address : {spray.disabled, spray.reduce}) {
        c->r[A14] = observed(c, rd_word(c, address));
        if (c->r[A14]) return true;
    }
    return false;
}

bool create_spray_sprite(gsp_t *c)
{
    if (!call_cpp<begin_object>(c, {{A0, 0}, {A1, 0}, {A2, spray.sprite}, {A3, 0},
                                   {A4, eq::sys::DMAWNZ}, {A5, 0}, {A6, 0}, {A7, 0}})) return false;
    wr_long(c, c->r[A13] + P::SP_OBJ, c->r[A8]);
    return true;
}

void spray_control(gsp_t *c, uint32_t control)
{
    wr_word(c, c->r[A13] + P::SP_OBJCONTROL, control);
    wr_word(c, c->r[A8] + D::OCTRL, control);
}

// Each wrestler's row has two 16.16 offsets. The horizontal offset follows the wrestler's facing.
void position_at_wrestler(gsp_t *c)
{
    const auto p = c->r[A13], owner = c->r[A11];
    const auto dx = rd_long(c, c->r[A7]), dy = rd_long(c, c->r[A7] + 32);
    c->r[A7] += 64;
    const auto x = rd_long(c, owner + W::OBJ_XPOS);
    const bool flip = rd_word(c, owner + W::OBJ_CONTROL) & D::M_FLIPH;
    wr_long(c, p + P::SP_OBJ_XPOS, flip ? x - dx : x + dx);
    wr_long(c, p + P::SP_OBJ_YPOS, rd_long(c, owner + W::OBJ_YPOS) - dy);
    wr_long(c, p + P::SP_OBJ_ZPOS, rd_long(c, owner + W::OBJ_ZPOS) - 2);
}

int start_spray_animation(gsp_t *c, bool normal)
{
    const auto p = c->r[A13];
    wr_long(c, p + P::SP_SHADOW_OBJ, 0);
    wr_long(c, p + P::SP_OBJ_ZVEL, particle_random(c, 2u << 16) - (1u << 16));
    wr_long(c, p + P::SP_GRAVITY, 0x200);
    wr_word(c, p + P::SP_DIE, 0);
    wr_word(c, p + P::SP_LIFESPAN, 60);
    auto animation = rd_long(c, c->r[A9]);
    if (normal && animation == spray.cough) {
        c->r[A14] = gsp_srl(c, rd_word(c, spray.rolling), 1);
        if (c->c) animation = spray.spit;
    }
    if (!call_cpp<change_particle_animation>(c, {{A0, animation}})) return 1;
    return sleep(c, spray.sleeper, 2, spray.wake);
}

int automatic_sweat(gsp_t *c)
{
    if (effects_disabled(c)) {
        native::hit(blocked);
        return die(c, spray.end);
    }
    native::hit(made);
    const auto owner = c->r[A11], p = c->r[A13];
    const auto count = particle_random(c, 2) + 1;
    c->r[A14] = rd_word(c, spray.opponents);
    c->r[A9] = count + (static_cast<int32_t>(c->r[A14]) <= 2);
    do {
        if (!create(c, eq::game::DEBRIS_PID, spray.glob)) return 1;
    } while (--c->r[A9]);
    gsp_push(c, c->r[A8]);
    if (!create_spray_sprite(c)) return 1;
    const auto arguments = gsp_pop(c);
    c->r[A9] = spray.effects + rd_word(c, arguments);
    c->r[A10] = 64 * rd_word(c, owner + W::WRESTLERNUM);
    c->r[A7] = rd_long(c, c->r[A9] + 32) + c->r[A10];
    const auto control = rd_word(c, owner + W::OBJ_CONTROL);
    const bool reverse = rd_long(c, c->r[A9]) == spray.reverse_spray;
    // SPRAYB toggles facing on the full control word. The other sprays inherit only the flip bit.
    const auto sprite_control = eq::sys::DMAWNZ | (reverse ? control ^ D::M_FLIPH : control & D::M_FLIPH);
    spray_control(c, sprite_control);
    const auto vx = reverse ? ((sprite_control & D::M_FLIPH) ? 0xfffd0000u : 0x30000u) : 0u;
    wr_long(c, p + P::SP_OBJ_XVEL, vx);
    wr_long(c, p + P::SP_OBJ_YVEL, 0);
    position_at_wrestler(c);
    return start_spray_animation(c, !reverse);
}

int request_sweat(gsp_t *c)
{
    c->r[A14] = rd_word(c, spray.opponents);
    if (!gsp_sub(c, c->r[A14], 3, 0)) {
        native::hit(blocked);
        return die(c, spray.end);
    }
    c->r[A0] = observed(c, rd_word(c, c->r[A8] + 16));
    if (!call(c, spray.chance)) return 1;
    if (c->c || c->z) {
        native::hit(blocked);
        return die(c, spray.end);
    }
    return automatic_sweat(c);
}

int start_arm_spray(gsp_t *c)
{
    const auto p = c->r[A13], owner = c->r[A11];
    gsp_push(c, c->r[A9]);
    if (!create_spray_sprite(c) || !call(c, spray.palette_get, {{A0, spray.palette}})) return 1;
    wr_word(c, c->r[A8] + D::OPAL, c->r[A0]);
    c->r[A10] = 64 * rd_word(c, owner + W::WRESTLERNUM);
    c->r[A7] = spray.arm_offsets + c->r[A10];
    const auto control = rd_word(c, c->r[A8] + D::OCTRL) | gsp_pop(c);
    spray_control(c, control);
    wr_long(c, p + P::SP_OBJ_XVEL, control & D::M_FLIPH ? 0xffff8000u : 0x8000u);
    position_at_wrestler(c);
    wr_long(c, p + P::SP_OBJ_YVEL, 0x40000);
    c->r[A9] = spray.arm_blood;
    return start_spray_animation(c, false);
}

int wake_spray(gsp_t *c)
{
    native::hit(tick);
    advance_particle(c);
    place_particle(c);
    if (!call_cpp<animate_particle>(c)) return 1;
    const auto p = c->r[A13];
    c->r[A0] = observed(c, rd_word(c, p + P::SP_DIE));
    if (!c->r[A0]) return sleep(c, spray.sleeper, 2, spray.wake);
    native::hit(ended);
    if (!call_cpp<remove_foreground_object>(c, {{A0, rd_long(c, p + P::SP_OBJ)}})) return 1;
    return die(c, spray.end);
}
} // namespace

bool broken_arm_blood(gsp_t *c)
{
    if (effects_disabled(c)) return true;
    native::hit(blood);
    c->r[A11] = rd_long(c, c->r[A13] + W::WHOIHIT);
    for (uint32_t facing : {D::M_FLIPH, 0u}) {
        c->r[A9] = facing;
        if (!create(c, eq::game::DEBRIS_PID, spray.blood)) return false;
    }
    c->r[A9] = particle_random(c, 2) + 2;
    do {
        if (!create(c, eq::game::DEBRIS_PID, spray.blood_glob)) return false;
    } while (--c->r[A9]);
    return true;
}

void bind_sweat(const Symbols &s)
{
    spray = {s("reduce_bog"), s("no_debris"), s("NUM_OPPS"), s("RNDPER"), s("GLOB_SWEAT"),
             s("DO_BLOOD_1"), s("GLOB_BLOOD"), s("SPITUP01"), s("SPITPUS_P"), s("pal_getf"),
             s("WHICH_SWEAT"), s("ARM_TBL"), s("ARM_BLOOD"), s("SPRAYB"), s("COUGH"), s("SPITAN"),
             s("ROLLING_COUNT"), s("SPECIAL::__blk1166.lp2.wake"), s("PRCSLP"), s("SUCIDE")};
}

bool register_particle_sweat(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sweat(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("BROKEN_ARM_BLOOD"), [](gsp_t *c){ return broken_arm_blood(c) ? returns(c) : 1; }},
        {spray.blood, start_arm_spray}, {s("CREATE_SWEAT"), request_sweat}, {s("AUTOMATIC_SWEAT"), automatic_sweat},
        {spray.wake, wake_spray}
    };
    if (!error.empty()) return false;
    for (auto [addr, fn] : entries) if (!gsp_native_register(addr, 1, fn, "SPECIAL: sweat spray")) {
        error = "cannot register sweat spray";
        return false;
    }
    return true;
}
} // namespace wwf::game

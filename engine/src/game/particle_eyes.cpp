// SPECIAL.ASM: the eyes scattered by a hit, from the parent request to the last bounce.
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
    uint32_t child, image, animations, signed_random, wake, sleeper, end;
} eyes;
native::Probe emitted("DO_EYES: created eyes"), tick("DO_EYES #lp4: a tick"), bounce("DO_EYES: ground bounce");

int start_eye(gsp_t *c)
{
    const auto proc = c->r[A13], owner = c->r[A11];
    if (!call_cpp<begin_object>(c, {{A0, 0}, {A1, 0}, {A2, eyes.image}, {A3, 0},
                                   {A4, eq::sys::DMAWNZ}, {A5, 0}, {A6, 0}, {A7, 0}})) return 1;
    const auto sprite = c->r[A8];
    wr_long(c, proc + P::SP_OBJ, sprite);
    const bool flip = (rd_word(c, owner + W::OBJ_CONTROL) & D::M_FLIPH) != 0;
    const auto control = eq::sys::DMAWNZ | (flip ? D::M_FLIPH : 0);
    wr_word(c, proc + P::SP_OBJCONTROL, control);
    wr_word(c, sprite + D::OCTRL, control);
    wr_long(c, proc + P::SP_OBJ_ZPOS, rd_long(c, owner + W::OBJ_ZPOS));
    const auto x = rd_long(c, owner + W::OBJ_XPOS);
    wr_long(c, proc + P::SP_OBJ_XPOS, flip ? x - (48u << 16) : x + (48u << 16));
    wr_long(c, proc + P::SP_OBJ_YPOS, rd_long(c, owner + W::OBJ_YPOS) + (100u << 16));
    wr_long(c, proc + P::SP_SHADOW_OBJ, 0);
    uint32_t speed;
    {
        // PUSHST keeps facing alive across the first random draw.
        Frame saved_facing(c);
        speed = particle_random(c, 1u << 16) + (1u << 16);
    }
    const auto vx = flip ? speed : 0u - speed;
    wr_long(c, proc + P::SP_OBJ_XVEL, vx);
    {
        Frame saved_direction(c);
        wr_long(c, proc + P::SP_OBJ_ZVEL, 0);
        if (!call(c, eyes.signed_random, {{A0, 3u << 16}})) return 1; // TODO(util): direct RNDRNGS.
        wr_long(c, proc + P::SP_OBJ_YVEL, c->r[A0] + (6u << 16));
        wr_long(c, proc + P::SP_GRAVITY, eq::game::GRAVITY);
        wr_long(c, proc + P::SP_GROUND_Y, rd_word(c, owner + W::GROUND_Y) << 16);
        wr_word(c, proc + P::SP_DIE, 0);
        wr_word(c, proc + P::SP_LIFESPAN, 120);
        c->r[A0] = particle_random(c, 1) * 64;
    }
    const auto direction = static_cast<int32_t>(vx) < 0 ? 0u : 32u;
    const auto animation = rd_long(c, eyes.animations + c->r[A0] + direction);
    if (!call_cpp<change_particle_animation>(c, {{A0, animation}})) return 1;
    return sleep(c, eyes.sleeper, 1, eyes.wake);
}

int tick_eye(gsp_t *c)
{
    native::hit(tick);
    const auto proc = c->r[A13];
    advance_particle(c);
    place_particle(c);
    if (!call_cpp<animate_particle>(c)) return 1;
    const auto y = rd_word(c, proc + P::SP_OBJ_YPOSINT);
    c->r[A1] = rd_word(c, proc + P::SP_GROUND_Y + 16);
    if (static_cast<int32_t>(y) <= static_cast<int32_t>(c->r[A1])) {
        native::hit(bounce);
        wr_word(c, proc + P::SP_OBJ_YPOSINT, c->r[A1]);
        const auto vy = rd_long(c, proc + P::SP_OBJ_YVEL);
        c->r[A1] = gsp_sra(c, vy, 2);
        wr_long(c, proc + P::SP_OBJ_YVEL, c->r[A1] - vy);
    }
    c->r[A0] = gsp_sub(c, rd_word(c, proc + P::SP_LIFESPAN), 1, 0);
    wr_word(c, proc + P::SP_LIFESPAN, c->r[A0]);
    if (c->r[A0]) return sleep(c, eyes.sleeper, 1, eyes.wake);
    if (!call_cpp<remove_foreground_object>(c, {{A0, rd_long(c, proc + P::SP_OBJ)}})) return 1;
    return die(c, eyes.end);
}
} // namespace

bool scatter_eyes(gsp_t *c)
{
    native::hit(emitted);
    c->r[A11] = c->r[A13];
    c->r[A9] = gsp_add(c, particle_random(c, 3), 2, 0);
    do {
        if (!create(c, eq::game::DEBRIS_PID, eyes.child)) return false;
    } while (--c->r[A9]);
    return true;
}

void bind_eye_particles(const Symbols &s)
{
    eyes = {s("CREATE_EYES"), s("SPITUP01"), s("WHICH_EYE"), s("RNDRNGS"), s("SPECIAL::__blk1192.lp4.wake"),
            s("PRCSLP"), s("SUCIDE")};
}

bool register_particle_eyes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_eye_particles(s);
    const auto start = s("DO_EYES");
    if (!error.empty()) return false;
    if (!gsp_native_register(start, 1, [](gsp_t *c){ return scatter_eyes(c) ? returns(c) : 1; }, "DO_EYES") ||
        !gsp_native_register(eyes.child, 1, start_eye, "CREATE_EYES") ||
        !gsp_native_register(eyes.wake, 1, tick_eye, "CREATE_EYES wake")) {
        error = "cannot register eye particles";
        return false;
    }
    return true;
}
} // namespace wwf::game

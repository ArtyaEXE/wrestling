// SPECIAL.ASM projectile processes, their sprites and the per-side collision lists.
#include "game/objects.h"
#include "game/particles.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace W = eq::plyr;
namespace D = eq::display;
struct {
    uint32_t list[3], shadow_image, salt_grow, salt_anim, salt_wake, world_x, sleeper, end;
} effects;
native::Probe salt_tick("yok_salt_spray: a tick"), salt_end("yok_salt_spray: the end"),
              linked("special object: added to collision list"), unlinked("special object: removed from collision list");

uint32_t collision_list(gsp_t *c, uint32_t process)
{
    c->r[A14] = rd_word(c, process + P::SP_PLYR_SIDE);
    const bool neutral = static_cast<int32_t>(c->r[A14]) < 0;
    c->r[A1] = effects.list[neutral ? 2 : unsigned(c->r[A14] != 0)];
    GSP_NZ(c, !neutral && c->r[A14] ? c->r[A1] : c->r[A14]);
    c->v = 0;
    return c->r[A1];
}

void insert_collision_object(gsp_t *c)
{
    native::hit(linked);
    const auto head = collision_list(c, c->r[A13]);
    wr_long(c, c->r[A0] + P::SP_NEXT, rd_long(c, head));
    wr_long(c, head, c->r[A0]);
}

void remove_collision_object(gsp_t *c)
{
    auto link = collision_list(c, c->r[A0]);
    for (;;) {
        c->r[A2] = rd_long(c, link);
        GSP_NZ(c, c->r[A2]);
        c->v = 0;
        if (!c->r[A2]) return;
        if (!gsp_sub(c, c->r[A0], c->r[A2], 0)) {
            native::hit(unlinked);
            wr_long(c, link, rd_long(c, c->r[A2] + P::SP_NEXT));
            return;
        }
        c->r[A1] = c->r[A2];
        link = c->r[A1] + P::SP_NEXT;
    }
}

template<bool Shadow>
bool create_particle_sprite(gsp_t *c)
{
    if (!Shadow) wr_word(c, c->r[A13] + P::SP_OBJCONTROL, eq::sys::DMAWNZ);
    if (!call_cpp<begin_object>(c, {{A0, 0}, {A1, 0}, {A2, effects.shadow_image}, {A3, Shadow ? 149u : 150u},
                                    {A4, eq::sys::DMAWNZ}, {A5, 0}, {A6, 0}, {A7, 0}})) return false;
    wr_long(c, c->r[A13] + (Shadow ? P::SP_SHADOW_OBJ : P::SP_OBJ), c->r[A8]);
    return true;
}

int move_salt(gsp_t *c)
{
    native::hit(salt_tick);
    advance_particle(c);
    place_particle(c);
    return sleep(c, effects.sleeper, 1, effects.salt_wake);
}

int start_salt(gsp_t *c)
{
    const auto p = c->r[A13], wrestler = c->r[A11];
    wr_word(c, p + P::SP_ID, 2);
    wr_long(c, p + P::SP_WRESPROC, wrestler);
    wr_word(c, p + P::SP_PLYR_SIDE, rd_word(c, wrestler + W::PLYR_SIDE));
    c->r[A0] = p;
    insert_collision_object(c);
    if (!call_cpp<create_particle_sprite<false>>(c)) return 1;
    const bool flipped = (rd_word(c, wrestler + W::OBJ_CONTROL) & D::M_FLIPH) != 0;
    if (flipped) wr_word(c, p + P::SP_OBJCONTROL, rd_word(c, p + P::SP_OBJCONTROL) | D::M_FLIPH);
    wr_long(c, p + P::SP_OBJ_XPOS, rd_long(c, wrestler + W::OBJ_XPOS) + ((flipped ? -54u : 54u) << 16));
    wr_long(c, p + P::SP_OBJ_XVEL, (flipped ? -7u : 7u) << 16);
    wr_long(c, p + P::SP_OBJ_ZPOS, rd_long(c, wrestler + W::OBJ_ZPOS));
    c->r[A3] = 91u << 16;
    wr_long(c, p + P::SP_OBJ_YPOS, rd_long(c, wrestler + W::OBJ_YPOS) + c->r[A3]);
    wr_word(c, p + P::SP_INRING, rd_word(c, wrestler + W::INRING));
    wr_long(c, p + P::SP_GROUND_Y, rd_word(c, wrestler + W::GROUND_Y) << 16);
    wr_long(c, p + P::SP_GRAVITY, 0x4800);
    wr_long(c, p + P::SP_OBJ_YVEL, 0x30000);
    wr_long(c, p + P::SP_OBJ_ZVEL, 0);
    wr_word(c, p + P::SP_DIE, 0);
    c->r[A9] = effects.salt_anim;
    if (!call_cpp<change_particle_animation>(c, {{A0, effects.salt_grow}})) return 1;
    return move_salt(c);
}

int wake_salt(gsp_t *c)
{
    if (!call_cpp<animate_particle>(c, {{A0, c->r[A9]}})) return 1;
    const auto process = c->r[A13];
    if (!rd_word(c, process + P::SP_DIE)) {
        const auto center = rd_word(c, effects.world_x + 16) + 200;
        c->r[A1] = rd_word(c, process + P::SP_OBJ_XPOSINT);
        const auto delta = static_cast<int32_t>(center - c->r[A1]);
        if (delta > -256 && delta < 256) return move_salt(c);
        // CMP 256 follows ABS before unlinking and may supply carry to the empty-list return.
        const auto distance = delta < 0 ? 0u - uint32_t(delta) : uint32_t(delta);
        gsp_sub(c, distance, 256, 0);
    }
    native::hit(salt_end);
    c->r[A0] = process;
    remove_collision_object(c);
    if (!call_cpp<remove_foreground_object>(c, {{A0, rd_long(c, process + P::SP_OBJ)}})) return 1;
    return die(c, effects.end);
}
} // namespace

bool register_particle_effects(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    effects = {{s("plyr1_objlist"), s("plyr2_objlist"), s("neutral_objlist")}, s("PINSHAD1"),
               s("salt_grow"), s("salt_anim"), s("SPECIAL::__blk546.inring.wake"), s("WORLDTLX"), s("PRCSLP"), s("SUCIDE")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("insert_special_objlist"), [](gsp_t *c){ insert_collision_object(c); return returns(c); }},
        {s("delete_special_objlist"), [](gsp_t *c){ remove_collision_object(c); return returns(c); }},
        {s("sp_create_obj"), [](gsp_t *c){ return create_particle_sprite<false>(c) ? returns(c) : 1; }},
        {s("sp_create_shadow"), [](gsp_t *c){ return create_particle_sprite<true>(c) ? returns(c) : 1; }},
        {s("yok_salt_spray"), start_salt}, {effects.salt_wake, wake_salt}
    };
    if (!error.empty()) return false;
    for (auto [address, fn] : entries) {
        if (!gsp_native_register(address, 1, fn, "SPECIAL: particle effects")) {
            error = "cannot register particle effects";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

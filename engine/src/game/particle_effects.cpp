// SPECIAL.ASM projectile processes, their sprites and the per-side collision lists.
#include "game/fighter_motion.h"
#include "game/objects.h"
#include "game/mproc.h"
#include "game/particles.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace W = eq::plyr;
namespace D = eq::display;
struct {
    uint32_t shadow_image, world_x, sleeper, end;
    struct Projectile { uint32_t x, speed, height, gravity, rise, start, loop, wake; } projectiles[3];
} effects;
uint32_t collision_lists[3];
uint32_t projectile_splats;
native::Probe salt_tick("yok_salt_spray: a tick"), salt_end("yok_salt_spray: the end"),
              linked("special object: added to collision list"), unlinked("special object: removed from collision list");

uint32_t collision_list(gsp_t *c, uint32_t process)
{
    c->r[A14] = rd_word(c, process + P::SP_PLYR_SIDE);
    const bool neutral = static_cast<int32_t>(c->r[A14]) < 0;
    c->r[A1] = collision_lists[neutral ? 2 : unsigned(c->r[A14] != 0)];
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

} // namespace

void bind_special_collision_lists(const Symbols &s)
{
    collision_lists[0] = s("plyr1_objlist");
    collision_lists[1] = s("plyr2_objlist");
    collision_lists[2] = s("neutral_objlist");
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

void bind_projectile_collision(const Symbols &s)
{
    bind_special_collision_lists(s);
    projectile_splats = s("__blk563#splat_tbl");
}

namespace {
bool splat_projectile(gsp_t *c, uint32_t projectile)
{
    auto &r = c->r;
    set_result_flags(c, r[A0] = projectile);
    {
        const Frame call(c);
        remove_collision_object(c);
    }
    const auto id = rd_word(c, projectile + P::SP_ID);
    r[A14] = gsp_add(c, gsp_sll(c, id, 5), projectile_splats, 0);
    set_result_flags(c, r[A0] = load_field(c, r[A14], 1));
    return call_cpp<change_particle_animation>(c);
}
}

bool collide_projectiles(gsp_t *c, uint32_t first, uint32_t second)
{
    auto &owner = c->r[A13];
    save_register(c, owner);
    save_register(c, second);
    set_result_flags(c, owner = first);
    if (!splat_projectile(c, first)) return false;
    owner = restore_register(c);
    if (!splat_projectile(c, second)) return false;
    owner = restore_register(c);
    return true;
}

namespace {
template<bool Shadow>
bool create_particle_sprite(gsp_t *c)
{
    if (!Shadow) wr_word(c, c->r[A13] + P::SP_OBJCONTROL, eq::sys::DMAWNZ);
    if (!call_cpp<begin_object>(c, {{A0, 0}, {A1, 0}, {A2, effects.shadow_image}, {A3, Shadow ? 149u : 150u},
                                    {A4, eq::sys::DMAWNZ}, {A5, 0}, {A6, 0}, {A7, 0}})) return false;
    wr_long(c, c->r[A13] + (Shadow ? P::SP_SHADOW_OBJ : P::SP_OBJ), c->r[A8]);
    return true;
}

int move_projectile(gsp_t *c, uint32_t wake)
{
    native::hit(salt_tick);
    advance_particle(c);
    place_particle(c);
    return sleep(c, effects.sleeper, 1, wake);
}

template<unsigned Id>
int start_projectile(gsp_t *c)
{
    const auto p = c->r[A13], wrestler = c->r[A11];
    const auto &shot = effects.projectiles[Id];
    wr_word(c, p + P::SP_ID, Id);
    wr_long(c, p + P::SP_WRESPROC, wrestler);
    wr_word(c, p + P::SP_PLYR_SIDE, fighter_word(c, wrestler, FighterWord::team));
    c->r[A0] = p;
    insert_collision_object(c);
    if (!call_cpp<create_particle_sprite<false>>(c)) return 1;
    const bool flipped = (rd_word(c, wrestler + W::OBJ_CONTROL) & D::M_FLIPH) != 0;
    if (flipped) wr_word(c, p + P::SP_OBJCONTROL, rd_word(c, p + P::SP_OBJCONTROL) | D::M_FLIPH);
    wr_long(c, p + P::SP_OBJ_XPOS, rd_long(c, wrestler + W::OBJ_XPOS) + ((flipped ? 0u - shot.x : shot.x) << 16));
    wr_long(c, p + P::SP_OBJ_XVEL, (flipped ? 0u - shot.speed : shot.speed) << 16);
    wr_long(c, p + P::SP_OBJ_ZPOS, rd_long(c, wrestler + W::OBJ_ZPOS));
    c->r[A3] = shot.height << 16;
    wr_long(c, p + P::SP_OBJ_YPOS, rd_long(c, wrestler + W::OBJ_YPOS) + c->r[A3]);
    wr_word(c, p + P::SP_INRING, fighter_word(c, wrestler, FighterWord::ring_level));
    wr_long(c, p + P::SP_GROUND_Y, fighter_word(c, wrestler, FighterWord::ground_height) << 16);
    wr_long(c, p + P::SP_GRAVITY, shot.gravity);
    wr_long(c, p + P::SP_OBJ_YVEL, shot.rise);
    wr_long(c, p + P::SP_OBJ_ZVEL, 0);
    wr_word(c, p + P::SP_DIE, 0);
    c->r[A4] = shot.start;
    c->r[A9] = shot.loop;
    if (!call_cpp<change_particle_animation>(c, {{A0, shot.start}})) return 1;
    return move_projectile(c, shot.wake);
}

template<bool Salt>
int wake_projectile(gsp_t *c)
{
    if (!call_cpp<animate_particle>(c, {{A0, c->r[A9]}})) return 1;
    const auto process = c->r[A13];
    const auto dead = rd_word(c, process + P::SP_DIE);
    if (!dead) {
        const auto center = rd_word(c, effects.world_x + 16) + 200;
        c->r[A1] = rd_word(c, process + P::SP_OBJ_XPOSINT);
        const auto delta = static_cast<int32_t>(center - c->r[A1]);
        if (delta > -256 && delta < 256) return move_projectile(c, effects.projectiles[Salt ? 2 : 0].wake);
        // CMP 256 follows ABS before unlinking and may supply carry to the empty-list return.
        const auto distance = delta < 0 ? 0u - uint32_t(delta) : uint32_t(delta);
        gsp_sub(c, distance, 256, 0);
    }
    native::hit(salt_end);
    // Combat unlinks a spirit before marking it dead. Off-screen spirits unlink themselves.
    if (Salt || !dead) {
        c->r[A0] = process;
        remove_collision_object(c);
    }
    if (!remove_foreground_object(c, rd_long(c, process + P::SP_OBJ))) return 1;
    return die(c, effects.end);
}

using namespace impact_fields;
struct {
    uint32_t wake[2], after_tick[2], after_return;
} impact;
native::Probe impact_tick("special_ani: a tick"), impact_frame("special_ani: the next frame"),
              impact_done("special_ani: end of animation"), impact_task("impact sprite: direct task");

SpriteStart impact_sprite(gsp_t *c, uint32_t proc, uint32_t frames)
{
    return {rd_long(c, frames + 16), rd_word(c, proc + kFlags), 0, rd_long(c, proc + kX),
            rd_long(c, proc + kY), rd_word(c, proc + kZ), rd_long(c, proc + kXVelocity),
            rd_long(c, proc + kYVelocity)};
}

bool begin_impact(gsp_t *c)
{
    const auto proc = c->r[A13];
    const auto frames = rd_long(c, proc + kAnim);
    const auto sprite = impact_sprite(c, proc, frames);
    c->r[B0] = rd_long(c, proc + kPalette);
    c->r[A11] = rd_word(c, frames);
    c->r[A10] = frames + 48;
    return call_cpp<begin_palette_object>(c, {{A0, sprite.x}, {A1, sprite.y}, {A2, sprite.image},
        {A3, sprite.depth}, {A4, sprite.flags}, {A5, sprite.id}, {A6, sprite.x_velocity}, {A7, sprite.y_velocity}});
}

bool next_impact_frame(gsp_t *c, ProcessLocals &locals)
{
    native::hit(impact_tick);
    auto &remaining = locals.a11;
    remaining = gsp_sub(c, remaining, 1, 0);
    if (remaining) return true;
    const auto frame = locals.a10;
    remaining = rd_word(c, frame);
    locals.a10 += 16;
    GSP_NZ(c, remaining);
    c->v = 0;
    if (!remaining) {
        native::hit(impact_done);
        if (remove_foreground_object(c, locals.a8)) die(c, effects.end);
        return false;
    }
    native::hit(impact_frame);
    const auto sprite = locals.a8, image = rd_long(c, frame + 16);
    c->r[A0] = image;
    locals.a10 += 32;
    wr_long(c, sprite + D::OIMG, image);
    apply_particle_image(c, sprite, image);
    c->r[A1] = rd_word(c, sprite + D::ODYOFF);
    GSP_NZ(c, c->r[A1]);
    c->v = 0;
    return true;
}

int impact_subroutine(gsp_t *c)
{
    auto locals = current_process_locals(c);
    const bool alive = next_impact_frame(c, locals);
    publish_process_locals(c, locals);
    if (alive) {
        set_program_counter(c, rd_long(c, c->r[A12]));
        c->r[A12] += 32;
        // RETP exchanges the return PC with A7; the following instruction starts #die.
        c->r[A7] = impact.after_return;
    }
    return 1;
}

template<bool Follow>
int start_impact(gsp_t *c)
{
    if (!uses_particle_task_state(c)) {
        c->r[A9] = c->r[A10];
        if (!call_cpp<begin_impact>(c)) return 1;
        return sleep(c, effects.sleeper, 1, impact.wake[Follow]);
    }
    native::hit(impact_task);
    auto task = read_process_task(c);
    const auto frames = rd_long(c, task.slot + kAnim);
    const auto start = impact_sprite(c, task.slot, frames);
    const auto sprite = add_palette_sprite(c, task.slot, start,
                                           rd_long(c, task.slot + kPalette), kGspBack, 2);
    if (!sprite) return 1;
    task.locals = {*sprite, task.locals.a10, frames + 48, rd_word(c, frames)};
    const auto result = sleep_task(c, effects.sleeper, 1, impact.wake[Follow], task.locals);
    // The fast walk can observe the depth and flags left by begin_ani in the previous task.
    return finish_task_walk_carryover(c, result, {start.depth, start.flags});
}

template<bool Follow>
int wake_impact(gsp_t *c)
{
    auto task = read_process_task(c);
    if (Follow) {
        c->r[A0] = rd_long(c, task.locals.a9 + W::OBJ_XVEL);
        wr_long(c, task.locals.a8 + D::OXVEL, c->r[A0]);
    }
    const bool direct = uses_particle_task_state(c);
    if (direct) native::hit(impact_task);
    else {
        // The reference leaves this JSRP return on the process stack when the sprite ends.
        save_process_word(c, c->r[A7] = impact.after_tick[Follow]);
    }
    if (!next_impact_frame(c, task.locals)) {
        publish_process_locals(c, task.locals);
        return 1;
    }
    if (!direct) c->r[A12] += 32;
    c->r[A7] = impact.after_return;
    return sleep_task(c, effects.sleeper, 1, impact.wake[Follow], task.locals);
}

struct {
    uint32_t disabled, reduce, emitter, impact, images, palette, wake;
} bucket;
native::Probe grain("salt_from_bucket: a particle"), empty_bucket("salt_from_bucket: done");

int sprinkle_salt(gsp_t *c)
{
    auto task = read_process_task(c);
    const auto owner = task.locals.a10;
    c->r[A1] = rd_word(c, owner + W::DEBRIS_X);
    GSP_NZ(c, c->r[A1]);
    c->v = 0;
    if (!c->r[A1]) {
        native::hit(empty_bucket);
        wr_word(c, bucket.disabled, 0);
        return die(c, effects.end);
    }
    native::hit(grain);
    const auto child = spawn_particle_for_task(c, task, bucket.impact);
    if (!child) return 1;
    task.locals.a9 = *child;
    wr_long(c, *child + kAnim, rd_long(c, bucket.images + 32 * particle_random(c, 3)));
    wr_long(c, *child + kPalette, bucket.palette);
    place_fountain_particle(c, *child, owner);
    return sleep_task(c, effects.sleeper, 2, bucket.wake, task.locals);
}

struct { uint32_t process, offsets, art, wake; } stars;
native::Probe star_tick("stars: a tick");

int start_stars(gsp_t *c)
{
    const auto proc = c->r[A13], owner = rd_long(c, proc + kOwner);
    const auto wrestler = fighter_word(c, owner, FighterWord::character);
    const auto table = rd_long(c, stars.art + wrestler * 32);
    wr_long(c, proc + kStarTable, table);
    c->r[A10] = table + 48;
    c->r[A11] = rd_word(c, table);
    if (!call_cpp<begin_object>(c, {{A0, rd_long(c, proc + kX)}, {A1, rd_long(c, proc + kY)},
            {A2, rd_long(c, table + 16)}, {A3, rd_word(c, proc + kZ)}, {A4, eq::sys::DMAWNZ | D::M_3D},
            {A5, 0}, {A6, 0}, {A7, 0}})) return 1;
    c->r[A9] = owner;
    GSP_NZ(c, owner);
    c->v = 0;
    return sleep(c, effects.sleeper, 1, stars.wake);
}

int tick_stars(gsp_t *c)
{
    native::hit(star_tick);
    const auto proc = c->r[A13], owner = c->r[A9], sprite = c->r[A8];
    c->r[A0] = rd_word(c, owner + W::STARS_FLAG);
    if (!c->r[A0]) {
        GSP_NZ(c, 0);
        c->v = 0;
        if (!remove_foreground_object(c, sprite)) return 1;
        return die(c, effects.end);
    }
    c->r[A0] = fighter_word(c, owner, FighterWord::mode);
    if (!gsp_sub(c, c->r[A0], W::MODE_ONGROUND, 0)) {
        const auto depth = rd_word(c, proc + kZ);
        const bool front = fighter_word(c, owner, FighterWord::next_facing) & (1u << eq::game::MOVE_UP_BIT);
        c->r[A0] = front ? gsp_add(c, depth, 1, 0) : gsp_sub(c, depth, 1, 0);
        wr_word(c, sprite + D::OZPOS, c->r[A0]);
    }
    if (!--c->r[A11]) {
        auto next = c->r[A10];
        while (!(c->r[A11] = rd_word(c, next))) next = rd_long(c, proc + kStarTable);
        c->r[A0] = rd_long(c, next + 16);
        c->r[A10] = next + 48;
        wr_long(c, sprite + D::OIMG, c->r[A0]);
        apply_particle_image(c, sprite, c->r[A0]);
        c->r[A1] = rd_word(c, sprite + D::ODYOFF);
        GSP_NZ(c, c->r[A1]);
        c->v = 0;
    }
    return sleep(c, effects.sleeper, 1, stars.wake);
}
} // namespace

void write_impact_depth(gsp_t *c, uint32_t child, uint32_t owner, uint32_t z)
{
    // The original compares the unshifted depth against a 16.16 limit, then writes its low word.
    c->r[A2] = z | 0x1000;
    if (fighter_word(c, owner, FighterWord::ring_level) && static_cast<int32_t>(c->r[A2]) <= (0x15ac << 16))
        c->r[A2] -= 0x1e5u << 16;
    if (rd_word(c, eq::gsp::HCOUNT) & 1) c->r[A2] += 5;
    wr_word(c, child + kZ, c->r[A2]);
}

void place_fountain_particle(gsp_t *c, uint32_t child, uint32_t owner, unsigned rng_offset)
{
    const auto x = rd_word(c, owner + W::OBJ_XPOSINT), dx = rd_word(c, owner + W::DEBRIS_X);
    const bool flip = rd_word(c, owner + W::OBJ_CONTROL) & D::M_FLIPH;
    c->r[A4] = eq::sys::DMAWNZ | D::M_3D | (flip ? D::M_FLIPH : 0);
    wr_long(c, child + kX, (flip ? x - dx : x + dx) << 16);
    wr_word(c, child + kFlags, c->r[A4]);
    const auto z = rd_word(c, owner + W::OBJ_ZPOSINT);
    const auto y = rd_word(c, owner + W::OBJ_YPOSINT) + rd_word(c, owner + W::DEBRIS_Y);
    c->r[A3] = z * eq::ring::Y_SCALE_MULTIPLIER - (y << 16);
    wr_long(c, child + kY, c->r[A3]);
    write_impact_depth(c, child, owner, z);
    wr_long(c, child + kXVelocity, draw_zero_to(c, 0x20000, rng_offset) - 0x10000);
    c->r[A0] = gsp_sub(c, draw_zero_to(c, 0x20000, rng_offset), 0x10000, 0);
    wr_long(c, child + kYVelocity, c->r[A0]);
}

bool create_particle_object(gsp_t *c) { return create_particle_sprite<false>(c); }
bool create_particle_shadow(gsp_t *c) { return create_particle_sprite<true>(c); }

namespace {
bool salt_bucket_disabled(gsp_t *c)
{
    for (const auto gate : {bucket.disabled, bucket.reduce}) {
        c->r[A14] = rd_word(c, gate);
        GSP_NZ(c, c->r[A14]);
        c->v = 0;
        if (c->r[A14]) return true;
    }
    return false;
}
}

bool request_salt_bucket_answer(gsp_t *c, bool &answer)
{
    const bool ok = request_salt_bucket(c);
    answer = c->c != 0;  // boundary: the carry the salt-bucket request leaves
    return ok;
}

bool request_salt_bucket(gsp_t *c)
{
    if (salt_bucket_disabled(c)) return true;
    for (auto reg : {A1, A4, A7, A10, A11}) push_word(c, c->r[reg]);
    c->r[A10] = c->r[A13];
    if (!create(c, eq::game::DEBRIS_PID, bucket.emitter)) return false;
    for (auto reg : {A11, A10, A7, A4, A1}) c->r[reg] = pop_word(c);
    return true;
}

std::optional<bool> try_animation_salt_bucket(gsp_t *c, const AnimationParticleCall &call)
{
    if (!can_spawn_processes(c, bucket.emitter, 1)) return std::nullopt;
    if (salt_bucket_disabled(c)) {
        c->r[A0] = call.callback_address;
        return true;
    }
    auto parent = call.parent;
    parent.locals.a10 = parent.slot;
    const auto a1 = c->r[A1], a7 = c->r[A7];
    if (!spawn_animation_particle(c, parent, bucket.emitter)) return false;
    c->r[A1] = a1;
    c->r[A7] = a7;
    return true;
}

void bind_animation_particles(const Symbols &s)
{
    bind_process_lists(s);
    bind_random(s);
    bind_eye_particles(s);
    bind_impact_emitters(s);
    bucket = {s("no_debris"), s("reduce_bog"), s("__blk318#salt_from_bucket"), s("impact_proc2"),
              s("__blk318#salt_exp_tbl"), s("SALTTR_P"), s("SPECIAL::__blk318.ok2s.wake")};
    stars = {s("dizzy_proc"), s("__blk249#dizzy_offsets"), s("__blk254#star_art"), s("SPECIAL::__blk254.loop.wake")};
}

bool create_dizzy_process(gsp_t *c)
{
    const auto wrestler = c->r[A13];
    c->r[A0] = rd_word(c, wrestler + W::STARS_FLAG);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (c->r[A0]) return true;
    if (!create(c, 0, stars.process)) return false;
    const auto child = c->r[A0];
    c->r[A9] = child;
    wr_long(c, child + kOwner, wrestler);
    wr_word(c, wrestler + W::STARS_FLAG, 1);
    c->r[A10] *= 32;
    const auto row = stars.offsets + fighter_word(c, wrestler, FighterWord::character) * 128 + c->r[A10];
    c->r[A8] = row + 16;
    const auto dx = rd_word(c, row);
    const auto x = rd_word(c, wrestler + W::OBJ_XPOSINT);
    const bool flip = rd_word(c, wrestler + W::OBJ_CONTROL) & D::M_FLIPH;
    wr_long(c, child + kX, (flip ? x - dx : x + dx) << 16);
    const auto z = rd_word(c, wrestler + W::OBJ_ZPOSINT);
    c->r[A14] = rd_word(c, row + 16);
    c->r[A1] = z * eq::ring::Y_SCALE_MULTIPLIER - ((rd_word(c, wrestler + W::OBJ_YPOSINT) + c->r[A14]) << 16);
    wr_long(c, child + kY, c->r[A1]);
    c->r[A0] = gsp_add(c, z | 0x1000, 1, 0);
    wr_word(c, child + kZ, c->r[A0]);
    return true;
}

bool init_special_collision_lists(gsp_t *c)
{
    c->r[A0] = 0;
    c->z = 1;
    for (auto list : collision_lists) wr_long(c,list,0);
    return true;
}

bool register_particle_effects(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    bind_animation_particles(s);
    bind_special_collision_lists(s);
    effects = { s("PINSHAD1"),
               s("WORLDTLX"), s("PRCSLP"), s("SUCIDE"),
               {{32, 7, 54, 0, 0, s("spirit_anim"), s("spirit_anim"), s("SPECIAL::__blk541.inring.wake")},
                {2, 4, 46, 0, 0, s("reaper_grow"), s("reaper_anim"), s("SPECIAL::__blk541.inring.wake")},
                {54, 7, 91, 0x4800, 0x30000, s("salt_grow"), s("salt_anim"), s("SPECIAL::__blk546.inring.wake")}}};
    impact = {{s("SPECIAL::__blk318.loop0.wake"), s("SPECIAL::__blk318.loop.wake")},
              {s("SPECIAL::__blk318#loop0.after_special_ani"), s("SPECIAL::__blk318#loop.after_special_ani")},
              s("__blk522#die")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("impact_proc"), start_impact<true>}, {s("impact_proc2"), start_impact<false>},
        {impact.wake[0], wake_impact<false>}, {impact.wake[1], wake_impact<true>},
        {s("begin_ani"), [](gsp_t *c){ return begin_impact(c) ? returns(c) : 1; }},
        {s("special_ani"), impact_subroutine},
        {s("create_bucket_salt"), [](gsp_t *c){ return request_salt_bucket(c) ? returns(c) : 1; }}, {bucket.emitter, sprinkle_salt}, {bucket.wake, sprinkle_salt},
        {s("create_dizzy_proc"), [](gsp_t *c){ return create_dizzy_process(c) ? returns(c) : 1; }},
        {stars.process, start_stars}, {stars.wake, tick_stars},
        {s("insert_special_objlist"), [](gsp_t *c){ insert_collision_object(c); return returns(c); }},
        {s("delete_special_objlist"), [](gsp_t *c){ remove_collision_object(c); return returns(c); }},
        {s("sp_create_obj"), [](gsp_t *c){ return create_particle_sprite<false>(c) ? returns(c) : 1; }},
        {s("sp_create_shadow"), [](gsp_t *c){ return create_particle_sprite<true>(c) ? returns(c) : 1; }},
        {s("init_special_objlist"), [](gsp_t *c){ init_special_collision_lists(c); return returns(c); }},
        {s("SPECIAL::und_spirit_pull"), start_projectile<0>}, {s("SPECIAL::und_spirit_push"), start_projectile<1>},
        {effects.projectiles[0].wake, wake_projectile<false>},
        {s("yok_salt_spray"), start_projectile<2>}, {effects.projectiles[2].wake, wake_projectile<true>}
    };
    if (!error.empty() || !register_impact_emitters(s)) return false;
    for (auto [address, fn] : entries) {
        if (!register_native_entry(address, fn, "SPECIAL: particle effects")) {
            error = "cannot register particle effects";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

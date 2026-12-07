// SPECIAL.ASM impact requests and the processes that emit their sprites.
#include "game/particles.h"
#include "game/mproc.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace W = eq::plyr;
namespace D = eq::display;
using namespace impact_fields;
struct {
    uint32_t disabled, reduce, count, offsets, palettes, art, salt_art, smoke;
    uint32_t burst, delayed, salt, sprite, stationary, fountain[2], color[2];
    uint32_t fountain_wake[2], burst_wake[2], salt_start, sleep, end;
    uint32_t tomb_debris, tomb_anim, tomb_offsets[2], tomb_settings[2], tomb_wake[2];
} fx;

native::Probe requested("impact: request"), sprayed("impact: fountain"), burst("impact: burst"),
              limited("impact: debris limit"), tomb("impact: tomb fragments");

uint32_t debris_gate(gsp_t *c)
{
    const auto disabled = rd_word(c, fx.disabled);
    return disabled ? disabled : rd_word(c, fx.reduce);
}

bool debris_disabled(gsp_t *c)
{
    c->r[A14] = debris_gate(c);
    set_result_flags(c, c->r[A14]);
    return c->r[A14] != 0;
}

template<bool Kick>
int head_fountain(gsp_t *c)
{
    auto task = read_process_task(c);
    const auto owner = task.locals.a10;
    c->r[A1] = rd_word(c, owner + W::DEBRIS_X);
    set_result_flags(c, c->r[A1]);
    if (!c->r[A1]) {
        c->r[A0] = 0;
        wr_word(c, fx.disabled, 0);
        return die(c, fx.end);
    }
    const auto child = spawn_particle_for_task(c, task, fx.stationary);
    if (!child) return 1;
    native::hit(sprayed);
    task.locals.a9 = *child;
    wr_long(c, *child + kPalette, fx.color[Kick]);
    // #stuff_it calls the RNG one level below the emitter.
    wr_long(c, *child + kAnim, rd_long(c, fx.art + 32 * draw_zero_to(c, 11, 64)));
    place_fountain_particle(c, *child, owner, 64);
    return sleep_task(c, fx.sleep, 2, fx.fountain_wake[Kick], task.locals);
}

template<bool Salt>
int emit_burst(gsp_t *c, ProcessTask task)
{
    const auto spawned = spawn_particle_for_task(c, task, fx.sprite);
    if (!spawned) return 1;
    const auto child = *spawned, owner = task.locals.a10, proc = task.slot;
    task.locals.a9 = child;
    native::hit(burst);
    const auto frame = particle_random(c, Salt ? 3 : 11);
    wr_long(c, child + kAnim, rd_long(c, (Salt ? fx.salt_art : fx.art) + 32 * frame));
    auto palette = fx.smoke;
    if (!Salt) {
        const auto attacker = rd_long(c, owner + W::WHOHITME);
        palette = rd_long(c, fx.palettes + 32 * rd_word(c, attacker + W::WRESTLERNUM));
    }
    wr_long(c, child + kPalette, palette);
    const bool flip = (rd_word(c, owner + W::OBJ_CONTROL) & D::M_FLIPH) != 0;
    c->r[A4] = eq::sys::DMAWNZ | D::M_3D | (flip ? D::M_FLIPH : 0);
    const auto dx = rd_word(c, proc + eq::mproc::PDATA);
    const auto x = rd_word(c, owner + W::OBJ_XPOSINT) + (flip ? 0u - dx : dx);
    wr_long(c, child + kX, (x + particle_random(c, 30) - 15) << 16);
    wr_word(c, child + kFlags, c->r[A4]);
    const auto z = rd_word(c, owner + W::OBJ_ZPOSINT);
    const auto y = rd_word(c, owner + W::OBJ_YPOSINT) + rd_word(c, proc + eq::mproc::PDATA + 16);
    c->r[A3] = z * eq::ring::Y_SCALE_MULTIPLIER - ((y + particle_random(c, 20) - 10) << 16);
    wr_long(c, child + kY, c->r[A3]);
    write_impact_depth(c, child, owner, z);
    wr_long(c, child + kXVelocity, 0);
    // The original rolls velocity and then clears it. The next effect uses the advanced RNG.
    gsp_sub(c, particle_random(c, 0x10000), 0x8000, 0);
    c->z = 1;
    wr_long(c, child + kYVelocity, 0);
    return sleep_task(c, fx.sleep, Salt ? 3 : 4, fx.burst_wake[Salt], task.locals);
}

template<bool Salt>
int start_burst(gsp_t *c)
{
    auto task = read_process_task(c);
    if (!Salt) {
        c->r[A14] = rd_word(c, fx.count);
        gsp_sub(c, c->r[A14], eq::game::DEBRIS_MAX, 0);
        if (static_cast<int32_t>(c->r[A14]) >= static_cast<int32_t>(eq::game::DEBRIS_MAX)) { native::hit(limited); return die(c, fx.end); }
        wr_word(c, fx.count, c->r[A14] + 1);
    }
    const auto offsets = task.locals.a11, proc = task.slot;
    wr_word(c, proc + eq::mproc::PDATA, offsets);
    wr_word(c, proc + eq::mproc::PDATA + 16, offsets >> 16);
    task.locals.a11 = 6;
    if (!Salt) {
        const auto attacker = rd_long(c, task.locals.a10 + W::WHOHITME);
        task.locals.a11 = rd_word(c, attacker + W::COMBO_COUNT) ? 1 : 4;
    }
    return emit_burst<Salt>(c, task);
}

template<bool Salt>
int resume_burst(gsp_t *c)
{
    auto task = read_process_task(c);
    if (--task.locals.a11) return emit_burst<Salt>(c, task);
    if (!Salt) {
        c->r[A14] = gsp_sub(c, rd_word(c, fx.count), 1, 0);
        wr_word(c, fx.count, c->r[A14]);
    }
    publish_process_locals(c, task.locals);
    return die(c, fx.end);
}

template<bool Double>
int emit_tomb_bits(gsp_t *c, ProcessTask task)
{
    native::hit(tomb);
    task.locals.a10 = fx.tomb_settings[Double];
    task.locals.a8 = fx.tomb_offsets[Double];
    for (int i = 0; i < (Double ? 2 : 1); ++i) {
        const auto child = spawn_particle_for_task(c, task, fx.tomb_debris);
        if (!child) return 1;
        c->r[A14] = fx.tomb_anim;
        set_result_flags(c, c->r[A14]);
        wr_long(c, *child + eq::special::SP_ANIMPTR, c->r[A14]);
    }
    return sleep_task(c, fx.sleep, 1, fx.tomb_wake[Double], task.locals);
}
template<bool Double>
int start_tomb_bits(gsp_t *c)
{
    if (debris_disabled(c)) return die(c, fx.end);
    auto task = read_process_task(c);
    task.locals.a9 = Double ? 4 : 3;
    return emit_tomb_bits<Double>(c, task);
}
template<bool Double>
int resume_tomb_bits(gsp_t *c)
{
    auto task = read_process_task(c);
    if (--task.locals.a9) return emit_tomb_bits<Double>(c, task);
    publish_process_locals(c, task.locals);
    return die(c, fx.end);
}
template<ImpactKind Kind>
int impact_entry(gsp_t *c) { return request_impact(c, Kind) ? returns(c) : 1; }

struct ImpactRequest {
    uint32_t recipient, emitter, offsets;
    unsigned delayed;
    bool suppress_debris;
};

ImpactRequest describe_impact(gsp_t *c, uint32_t attacker, ImpactKind kind)
{
    using K = ImpactKind;
    const auto recipient = kind == K::salt ? attacker : rd_long(c, attacker + W::WHOIHIT);
    ImpactRequest request{recipient, fx.burst, 0, 0, false};
    switch (kind) {
    case K::regular:
        request.offsets = rd_long(c, fx.offsets + 32 * rd_word(c, recipient + W::WRESTLERNUM));
        request.delayed = 1;
        break;
    case K::fire_kick: request.offsets = (56u << 16) | 19; request.delayed = 1; break;
    case K::pin: request.offsets = (10u << 16) | 1; request.delayed = 2; break;
    case K::salt: request.offsets = 56u << 16; request.emitter = fx.salt; break;
    case K::fire_punch: request.offsets = 88u << 16; break;
    case K::uppercut:
    case K::flying_kick:
        request.offsets = 88u << 16;
        request.emitter = fx.fountain[kind == K::flying_kick];
        request.suppress_debris = true;
        break;
    }
    return request;
}

void finish_impact_request(gsp_t *c, const ImpactRequest &request)
{
    if (request.suppress_debris) {
        c->r[A0] = 1;
        wr_word(c, fx.disabled, 1);
    }
}
} // namespace

bool request_impact_answer(gsp_t *c, ImpactKind kind, bool &answer)
{
    const bool ok = request_impact(c, kind);
    answer = c->c != 0;  // boundary: the carry the impact request leaves
    return ok;
}

bool request_impact(gsp_t *c, ImpactKind kind)
{
    native::hit(requested);
    if (kind != ImpactKind::salt && debris_disabled(c)) return true;
    for (auto reg : {A1, A4, A7, A10, A11}) push_word(c, c->r[reg]);
    const auto request = describe_impact(c, c->r[A13], kind);
    c->r[A10] = request.recipient;
    c->r[A11] = request.offsets;
    if (!create(c, eq::game::DEBRIS_PID, request.emitter)) return false;
    for (unsigned i = 0; i < request.delayed; ++i)
        if (!create(c, eq::game::DEBRIS_PID, fx.delayed)) return false;
    finish_impact_request(c, request);
    for (auto reg : {A11, A10, A7, A4, A1}) c->r[reg] = pop_word(c);
    return true;
}

std::optional<bool> try_animation_impact(gsp_t *c, const AnimationParticleCall &call, ImpactKind kind)
{
    // The disabled path must not fetch the opponent or its offset row.
    if (const auto gate = kind == ImpactKind::salt ? 0 : debris_gate(c)) {
        native::hit(requested);
        c->r[A14] = gate;
        c->r[A0] = call.callback_address;
        return true;
    }
    const auto request = describe_impact(c, call.parent.slot, kind);
    if (!can_spawn_processes(c, request.emitter, request.delayed + 1)) return std::nullopt;
    native::hit(requested);
    auto parent = call.parent;
    parent.locals.a10 = request.recipient;
    parent.locals.a11 = request.offsets;
    const auto a1 = c->r[A1], a7 = c->r[A7];
    if (!spawn_animation_particle(c, parent, request.emitter)) return false;
    for (unsigned i = 0; i < request.delayed; ++i)
        if (!spawn_animation_particle(c, parent, fx.delayed)) return false;
    finish_impact_request(c, request);
    c->r[A1] = a1;
    c->r[A7] = a7;
    return true;
}

void bind_impact_emitters(const Symbols &s)
{
    fx = {s("no_debris"), s("reduce_bog"), s("debris_count"), s("__blk318#offset_t"), s("__blk318#pal_t"),
          s("__blk318#exp_tbl"), s("__blk497#salt_exp_tbl"), s("SMOKE_P"), s("__blk318#explosions"),
          s("__blk318#explosions2"), s("explosions_salt"), s("impact_proc"), s("impact_proc2"),
          {s("__blk318#head_fountain"), s("__blk318#head_fountain_kick")}, {s("BLUEEX_P"), s("XPLODE_P")},
          {s("SPECIAL::__blk318.cont.wake"), s("SPECIAL::__blk318.cont_k.wake")},
          {s("SPECIAL::__blk318.ok.wake"), s("SPECIAL::__blk497.ok.wake")}, s("SPECIAL::explosions_salt.wake"),
          s("PRCSLP"), s("SUCIDE"), s("react_debris2"), s("tombbit_anim"),
          {s("__blk1120#xyz_off"), s("__blk1120#xyz_off2")}, {s("__blk1120#tmb_debris"), s("__blk1120#tmb_debris2")},
          {s("SPECIAL::__blk1120.lp.wake"), s("SPECIAL::__blk1120.lp2.wake")}};
}

bool register_impact_emitters(const Symbols &s)
{
    using K = ImpactKind;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("create_impact"), impact_entry<K::regular>}, {s("create_impact2"), impact_entry<K::fire_kick>},
        {s("create_impact3"), impact_entry<K::fire_punch>}, {s("create_impact4"), impact_entry<K::uppercut>},
        {s("create_impact5"), impact_entry<K::pin>}, {s("create_impact_salt"), impact_entry<K::salt>},
        {s("create_impact_flykick"), impact_entry<K::flying_kick>},
        {fx.fountain[0], head_fountain<false>}, {fx.fountain_wake[0], head_fountain<false>},
        {fx.fountain[1], head_fountain<true>}, {fx.fountain_wake[1], head_fountain<true>},
        {fx.burst, start_burst<false>},
        {fx.delayed, [](gsp_t *c){ return sleep_task(c, fx.sleep, 1, fx.burst, read_process_task(c).locals); }},
        {fx.salt, [](gsp_t *c){ return sleep_task(c, fx.sleep, 5, fx.salt_start, read_process_task(c).locals); }},
        {fx.salt_start, start_burst<true>},
        {fx.burst_wake[0], resume_burst<false>}, {fx.burst_wake[1], resume_burst<true>},
        {s("und_tombbits"), start_tomb_bits<false>}, {s("und_tombbits2"), start_tomb_bits<true>},
        {fx.tomb_wake[0], resume_tomb_bits<false>}, {fx.tomb_wake[1], resume_tomb_bits<true>}
    };
    if (!s.error.empty()) return false;
    for (auto [addr, fn] : entries)
        if (!register_native_entry(addr, fn, "SPECIAL: impact emitter")) {
            s.error = "cannot register impact emitter";
            return false;
        }
    return true;
}
} // namespace wwf::game

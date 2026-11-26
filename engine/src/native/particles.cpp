#include "game/particles.h"
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t SP_STANDARD_BOUNCE = 0xFF8629D0u,
                   PRCSLP_A = 0xFF818480u;
constexpr uint32_t GLOB = 0xFF879890u, GLOB_WAKE = 0xFF8798D0u, GLOB_R_ANIM = 0xFF879930u, GLOB_R_CHANGE = 0xFF879B60u,
                   GLOB_DIE = 0xFF879B90u, SPLASH_A = 0xFF87C930u, SPLASH_B = 0xFF87CA60u;
constexpr uint32_t PCNT_A = 0x010F22A0u, ROLLING_COUNT = 0x0105C440u, Y_SCALE_MULTIPLIER = 0x3566;
constexpr uint32_t SP_OBJ_XPOS = 0x100, SP_OBJ_YPOS = 0x120, SP_OBJ_YPOSINT = 0x130, SP_OBJ_ZPOS = 0x140,
                   SP_OBJ_ZPOSINT = 0x150, SP_OBJCONTROL = 0x180, SP_ANIBASE = 0x190, SP_ANIPC = 0x1B0,
                   SP_ANICNT = 0x1D0, SP_LIFESPAN = 0x1E0, SP_DIE = 0x1F0, SP_OBJ = 0x230, SP_SHADOW_OBJ = 0x250,
                   SP_INRING = 0x350, SP_GROUND_Y = 0x360, SP_GRAVITY = 0x380, SP_OBJ_XVEL = 0x3A0,
                   SP_OBJ_YVEL = 0x3C0, SP_OBJ_ZVEL = 0x3E0, SP_HITGND_CODE = 0x420;
constexpr uint32_t OXVAL = 0x80, OXPOS = 0x90, OYVAL = 0xA0, OYPOS = 0xB0, OZVAL = 0xC0, OCTRL = 0xF0, OSAG = 0x110,
                   OSIZE = 0x130, OPAL = 0x150, OIMG = 0x170, ODXOFF = 0x220, ODYOFF = 0x230, ICMAP = 0x70,
                   ISAG = 0x40, IANIOFFX = 0x20, IANIOFFY = 0x30, ICTRL = 0x60;

Probe p_glob("glob_loop: a tick"),
    p_glob_gnd("glob_loop: on the ground: splash"), p_glob_die("glob_loop: dies (the original)");

// The remaining legacy particle processes still use call_leaf and its RETS convention.
template<void (*Routine)(gsp_t *)>
bool motion_leaf(gsp_t *c, Blocks &)
{
    Routine(c);
    leaf_rets(c);
    return true;
}

template<bool (*Routine)(gsp_t *)>
bool script_leaf(gsp_t *c, Blocks &)
{
    if (!Routine(c)) return false;
    leaf_rets(c);
    return true;
}

// The ends of the particle processes: DELOBJ the object (and its shadow), (debris: one less), SUCIDE.
constexpr uint32_t DELOBJ_A = 0xFF803660u, SUCIDE_END = 0xFF8185E0u,
                   SP_OBJ_L = 0x230;
constexpr uint32_t GLOB_DIE2 = 0xFF879BE0u, SW_DIE_A = 0xFF877440u,
                   SW_DIE2 = 0xFF877490u;
Probe p_sp_end("particle: the end (DELOBJ, SUCIDE)");
// `at`: move *a13(off),a0,L / calla DELOBJ (returns to `ret`).
bool sp_delobj(gsp_t *c, Blocks &blk, uint32_t at, uint32_t off, uint32_t ret)
{
    hit(p_sp_end);
    LEAF_BLK(at, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + off, 1);
    call_original(c, DELOBJ_A, ret);
    return false;
}
// `at`: jauc SUCIDE.
bool sp_sucide(gsp_t *c, Blocks &blk, uint32_t at)
{
    LEAF_BLK(at, 1);
    c->pc = SUCIDE_END;
    return false;
}
template <uint32_t A>
bool sp_end_entry(gsp_t *c, Blocks &blk)
{
    switch (A) {
    case GLOB_DIE: return sp_delobj(c, blk, A, SP_OBJ_L, GLOB_DIE2);
    case SW_DIE_A: return sp_delobj(c, blk, A, SP_OBJ_L, SW_DIE2);
    default: return sp_sucide(c, blk, A);
    }
}

// The start of CREATE_SWEAT: a random chance (RNDPER, the original's native entry) that usually
// says no (then SUCIDE). Yes: the rest is the original's.
namespace starts {
constexpr uint32_t RNDPER_A = 0xFF80FE30u, SWEAT = 0xFF876960u, SW_RND = 0xFF8769D0u, SW_R = 0xFF876A20u,
                   SW_NO = 0xFF877490u, SW_YES = 0xFF876A40u;
}
Probe p_start_no("CREATE_SWEAT / react_debris: not this time"), p_start_yes("CREATE_SWEAT / react_debris: yes (the original)");
bool starts_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace starts;
    switch (at) {
    case SWEAT: {
        LEAF_BLK(SWEAT, 3);
        c->r[A14] = mov_ld(c, 0x011B46E0u, 0);                      // NUM_OPPS
        gsp_sub(c, c->r[A14], 3, 0);
        if (c->z) return sp_sucide(c, blk, SW_NO);
        LEAF_BLK(SW_RND, 2);
        c->r[A0] = mov_ld(c, c->r[A8] + 0x10, 0);
        call_original(c, RNDPER_A, SW_R);
        return false;
    }
    case SW_R:
        LEAF_BLK(SW_R, 1);
        if (c->c || c->z) {                                         // jrls NO_DO_SWEAT
            hit(p_start_no);
            return sp_sucide(c, blk, SW_NO);
        }
        hit(p_start_yes);
        continue_original(c, SW_YES);
        return false;
    default:
        return false;
    }
}
template <uint32_t A>
bool starts_entry(gsp_t *c, Blocks &blk) { return starts_at(c, blk, A); }

bool glob_loop_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case GLOB: break;
    case GLOB_WAKE: goto wake;
    case GLOB_R_ANIM: goto r_anim;
    case GLOB_R_CHANGE: goto no_gnd;
    default: return false;
    }
loop:
    LEAF_BLK(GLOB, 2);                                              // glob_loop: SLEEPK 1
    c->r[A0] = 1;                                                   // movk
    call_original(c, PRCSLP_A, GLOB_WAKE);
    return false;
wake:
    hit(p_glob);
    LEAF_BLK(GLOB_WAKE, 1);
    if (!call_leaf(c, 0xFF8798F0u, motion_leaf<game::advance_particle>)) return false;
    LEAF_BLK(0xFF8798F0u, 1);
    if (!call_leaf(c, 0xFF879910u, motion_leaf<game::place_particle>)) return false;
    LEAF_BLK(0xFF879910u, 1);
    if (!call_leaf(c, GLOB_R_ANIM, script_leaf<game::animate_particle>)) return false;
r_anim:
    LEAF_BLK(GLOB_R_ANIM, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YVEL, 1);
    if (!c->z) {
        LEAF_BLK(0xFF879960u, 4);
        c->r[A0] = mov_ld(c, c->r[A13] + SP_OBJ_YPOSINT, 0);
        c->r[A1] = mov_ld(c, c->r[A13] + SP_GROUND_Y + 0x10, 0);
        gsp_sub(c, c->r[A0], c->r[A1], 0);
        if (!is_gt(c)) {
            hit(p_glob_gnd);
            LEAF_BLK(0xFF8799C0u, 11);
            c->r[A1] = gsp_sll(c, c->r[A1], 16);
            gsp_st(c, c->r[A13] + SP_OBJ_YPOS, 1, c->r[A1]);
            c->r[A0] = 0;
            c->z = 1;
            gsp_st(c, c->r[A13] + SP_OBJ_YVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_OBJ_XVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_OBJ_ZVEL, 1, c->r[A0]);
            gsp_st(c, c->r[A13] + SP_GRAVITY, 1, c->r[A0]);
            c->r[A0] = mov(c, SPLASH_A);
            c->r[A14] = mov_ld(c, ROLLING_COUNT, 0);
            c->r[A14] = gsp_srl(c, c->r[A14], 1);
            if (c->c) {
                LEAF_BLK(0xFF879B00u, 1);
                c->r[A0] = mov(c, SPLASH_B);
            }
            LEAF_BLK(0xFF879B30u, 1);
            if (!call_leaf(c, GLOB_R_CHANGE, script_leaf<game::change_particle_animation>)) return false;
        }
    }
no_gnd:
    LEAF_BLK(GLOB_R_CHANGE, 2);                                     // #no_gnd
    c->r[A0] = mov_ld(c, c->r[A13] + SP_DIE, 0);
    if (c->z) goto loop;
    hit(p_glob_die);
    return sp_end_entry<GLOB_DIE>(c, blk);
}

// The sweat process's #lp2 (SPECIAL __blk1166): SLEEPK 2, sp_velocity_add, sp_update_pos_single, sp_animate, until
// it dies (DELOBJ, DIE: the original).
constexpr uint32_t SW_LP = 0xFF877370u, SW_WAKE = 0xFF8773B0u, SW_R_ANIM = 0xFF877410u, SW_DIE = 0xFF877440u;
bool sweat_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == SW_WAKE) goto wake;
    if (at == SW_R_ANIM) goto r_anim;
    for (;;) {
        LEAF_BLK(SW_LP, 2);                                         // #lp2: SLEEPK 2
        c->r[A0] = 2;
        call_original(c, PRCSLP_A, SW_WAKE);
        return false;
    wake:
        LEAF_BLK(SW_WAKE, 1);
        if (!call_leaf(c, 0xFF8773D0u, motion_leaf<game::advance_particle>)) return false;
        LEAF_BLK(0xFF8773D0u, 1);
        if (!call_leaf(c, 0xFF8773F0u, motion_leaf<game::place_particle>)) return false;
        LEAF_BLK(0xFF8773F0u, 1);
        if (!call_leaf(c, SW_R_ANIM, script_leaf<game::animate_particle>)) return false;
    r_anim:
        LEAF_BLK(SW_R_ANIM, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + SP_DIE, 0);
        if (!c->z) {
            return sp_end_entry<SW_DIE_A>(c, blk);
        }
    }
}
template <uint32_t A>
bool sweat_entry(gsp_t *c, Blocks &blk)
{
    return sweat_at(c, blk, A);
}

template <uint32_t A>
bool glob_entry(gsp_t *c, Blocks &blk)
{
    return glob_loop_at(c, blk, A);
}
}  // namespace

bool register_particles(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"PRCSLP", PRCSLP_A},
        {"glob_loop", GLOB}, {"SPLASH_A", SPLASH_A}, {"SPLASH_B", SPLASH_B}, {"PCNT", PCNT_A},
        {"ROLLING_COUNT", ROLLING_COUNT}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("SPECIAL.ASM (particles) is not laid out as expected: ") + name;
            return false;
        }
    if (!game::register_particle_motion(sym, error) || !game::register_particle_animation(sym, error) ||
        !game::register_particle_effects(sym, error) || !game::register_particle_eyes(sym, error) ||
        !game::register_particle_debris(sym, error)) return false;
    if (!register_leaves(sym, error, {{"glob_loop", GLOB, leaf_entry<glob_entry<GLOB>>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {GLOB_WAKE, leaf_entry<glob_entry<GLOB_WAKE>>},
        {GLOB_R_ANIM, leaf_entry<glob_entry<GLOB_R_ANIM>>},
        {GLOB_R_CHANGE, leaf_entry<glob_entry<GLOB_R_CHANGE>>},
        {SW_LP, leaf_entry<sweat_entry<SW_LP>>},
        {SW_WAKE, leaf_entry<sweat_entry<SW_WAKE>>},
        {SW_R_ANIM, leaf_entry<sweat_entry<SW_R_ANIM>>},
        {GLOB_DIE, leaf_entry<sp_end_entry<GLOB_DIE>>},
        {starts::SWEAT, leaf_entry<starts_entry<starts::SWEAT>>},
        {starts::SW_R, leaf_entry<starts_entry<starts::SW_R>>},
        {GLOB_DIE2, leaf_entry<sp_end_entry<GLOB_DIE2>>},
        {SW_DIE_A, leaf_entry<sp_end_entry<SW_DIE_A>>},
        {SW_DIE2, leaf_entry<sp_end_entry<SW_DIE2>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "particles (a loop, or a return into one)")) {
            error = "cannot register native particle entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native

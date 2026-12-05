#include "../machine_compare.h"
#include "game/mat_sounds.h"
#include "game/sound_effects.h"
#include "game/walk.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
bool register_images(const SymbolLookup &, std::string &);
bool register_walk(const SymbolLookup &, std::string &);
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace wwf::game;
namespace P = eq::plyr;
namespace G = eq::game;
namespace N = eq::anim;
namespace R = eq::ring;

enum class Entry { velocity, walk, bounce };

bool prepare(machine::Machine &m, bool native, std::string &error)
{
    gsp_native_clear();
    if (!m.load_state("ladder.state")) return false;
    game_ram_bytes = m.ram.data();
    gsp_set_st(&m.cpu, 0x30);
    m.cpu.r[SP] = eq::sys::STCKST;
    m.cpu.r[A13] = m.symbol("SPRCSTR");
    // A3/A4 are inputs too (configure): the on-ground path reads what its caller left there.
    if (!native) return true;
    const auto sym = [&](const char *name) { return m.symbol(name); };
    return register_walk(sym, error) && register_anim(sym, error) && register_images(sym, error) &&
           register_wrestle_leaves(sym, error) && register_mat_sounds(sym, error) && register_sound_effects(sym, error);
}

void configure(machine::Machine &m, Entry entry, uint32_t direction, unsigned variant, uint32_t a3)
{
    auto *c = &m.cpu;
    const auto fighter = c->r[A13];
    const auto opponent = fighter + eq::mproc::SPRCSIZ;
    const auto character = variant % 9;
    c->r[A3] = a3;
    c->r[A4] = G::MOVE_DOWN;
    wr_word(c, fighter + P::WRESTLERNUM, character);
    wr_word(c, fighter + P::CLOSEST_NUM, 1);
    wr_long(c, m.symbol("process_ptrs") + 32, opponent);
    wr_word(c, opponent + P::PLYRMODE, variant == 2 ? P::MODE_ONGROUND :
            variant == 3 ? P::MODE_DEAD : P::MODE_NORMAL);
    wr_word(c, fighter + P::PLYRMODE, P::MODE_RUNNING);
    wr_word(c, fighter + P::MOVE_DIR, direction);
    wr_word(c, fighter + P::FACING_DIR, direction & G::MOVE_RIGHT ? G::MOVE_UP_LEFT : G::MOVE_UP_RIGHT);
    wr_word(c, fighter + P::NEW_FACING_DIR, G::MOVE_DOWN_LEFT);
    wr_word(c, fighter + P::CAN_MOVE_DIR, variant == 1 ? G::MOVE_DOWN : 0);
    wr_word(c, fighter + P::WALK_FAST, variant == 4);
    wr_word(c, fighter + P::RISK, variant == 8 ? 0x8001 : 1);
    wr_word(c, fighter + P::ANIMODE, variant == 6 ? N::MODE_INTURN : 0);
    wr_word(c, fighter + P::ANIMODE2, variant == 5 ? N::MODE_UNINT : 0);
    wr_word(c, m.symbol("PCNT"), variant == 7 ? 32 : 33);
    wr_long(c, m.symbol("match_time"), 100);
    if (variant == 8) c->r[A4] = G::MOVE_UP;
    if (entry != Entry::bounce) return;

    const bool right = (direction & G::MOVE_RIGHT) != 0;
    const auto line = m.symbol(right ? "vln_right_rope" : "vln_left_rope");
    const auto row = line + 0x40 + (R::RING_Z_CENTER - rd_word(c, line + 16)) * 16;
    const auto rope = rd_word(c, row);
    const auto offset = rd_word(c, m.symbol("__blk586#bounce_xoffsets") + 16 * character);
    const auto limit = right ? rope + offset : rope - offset;
    const auto contact = limit + (variant % 3) - 1;
    wr_word(c, fighter + P::OBJ_ZPOSINT, R::RING_Z_CENTER);
    wr_word(c, fighter + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1), contact);
    wr_word(c, fighter + P::RISK, variant == 3 ? 5 : 0);
    wr_word(c, fighter + P::GETUP_TIME, variant == 4 ? 3 : 0);
    wr_word(c, fighter + P::INRING, variant == 5);
    if (variant == 6) wr_word(c, fighter + P::PLYRMODE, P::MODE_DEAD);
}

// set_velocities scales Z slower by MULT when (a3|a4) has both vertical bits and the opponent is down: the original
// does not load a3/a4 on that path, so the caller's A3/A4 decide the branch. Same inputs but A3 = 0x3AD (low bits 01)
// against 0x3AC (low bits 00) with A4 = MOVE_DOWN must give the scaled and the plain Z.
constexpr uint32_t kA3Inputs[] = {G::MOVE_UP, 0x3AD, 0x3AC};
constexpr size_t kA3Cases = sizeof(kA3Inputs) / sizeof(kA3Inputs[0]);
constexpr uint32_t kSlower = 256 * 90 / 100;  // MULT

uint32_t scaled_by_mult(uint32_t value)
{
    return static_cast<uint32_t>(static_cast<int64_t>(static_cast<int32_t>(value)) * kSlower >> 8);
}
}

int check_movement()
{
    machine::Machine original, reference, direct;
    std::string error;
    for (auto *m : {&original, &reference, &direct})
        if (!m->init("../../xlat", error)) return 2;
    unsigned cases = 0, stopped = 0, walked = 0, bounced = 0, z_scaled = 0, z_ignored = 0;
    for (auto entry : {Entry::velocity, Entry::walk, Entry::bounce}) {
        const char *name = entry == Entry::velocity ? "set_velocities" :
                           entry == Entry::walk ? "execute_walk" : "bounce_off_ropes";
        for (uint32_t direction = 0; direction < 16; ++direction)
            for (unsigned variant = 0; variant < 9; ++variant) {
                if (entry == Entry::bounce && direction != G::MOVE_LEFT && direction != G::MOVE_RIGHT) continue;
                const size_t a3_cases = entry == Entry::velocity ? kA3Cases : 1;
                uint32_t x_velocity[kA3Cases]{}, z_velocity[kA3Cases]{};
                for (size_t a3_case = 0; a3_case < a3_cases; ++a3_case) {
                    const auto a3 = kA3Inputs[a3_case];
                    for (auto *m : {&original, &reference, &direct}) {
                        if (!prepare(*m, m != &original, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
                        configure(*m, entry, direction, variant, a3);
                        auto *c = &m->cpu;
                        const auto fighter = c->r[A13];
                        const auto address = m->symbol(name);
                        bool ok = true;
                        if (m != &direct) {
                            ok = call(c, address);
                        } else {
                            WalkDirections directions{c->r[A3], c->r[A4]};
                            if (entry == Entry::velocity) apply_walk_velocity(c, fighter, directions);
                            if (entry == Entry::walk) ok = apply_walking(c, fighter, directions);
                            if (entry == Entry::bounce) ok = apply_rope_bounce(c, fighter);
                            if (entry != Entry::bounce) {
                                c->r[A3] = directions.movement;
                                c->r[A4] = directions.facing;
                            }
                        }
                        if (!ok || (m == &reference && !gsp_native_find(address)->calls)) {
                            std::fprintf(stderr, "%s direction %u variant %u A3 %08X failed at %08x\n", name,
                                         direction, variant, a3, c->pc);
                            return 1;
                        }
                        if (m == &original && entry == Entry::velocity) {
                            x_velocity[a3_case] = rd_long(c, fighter + P::OBJ_XVEL);
                            z_velocity[a3_case] = rd_long(c, fighter + P::OBJ_ZVEL);
                        }
                        if (m == &original && entry == Entry::walk) {
                            const auto movement = rd_long(c, fighter + P::OBJ_XVEL) || rd_long(c, fighter + P::OBJ_ZVEL);
                            if (movement) ++walked; else ++stopped;
                        }
                        if (m == &original && entry == Entry::bounce && rd_word(c, fighter + P::PLYRMODE) == P::MODE_BOUNCING)
                            ++bounced;
                    }
                    constexpr uint32_t outputs = (1u << SP) | (1u << A13) | (1u << A3) | (1u << A4);
                    const bool reference_matches = machine_comparison::same(original, reference);
                    const bool direct_matches = machine_comparison::same(original, direct, 256, ~outputs, 0);
                    if (!reference_matches || !direct_matches) {
                        std::fprintf(stderr, "%s direction %u variant %u A3 %08X reference %s direct %s ST %08x/%08x/%08x\n",
                                     name, direction, variant, a3, reference_matches ? "matches" : "differs",
                                     direct_matches ? "matches" : "differs", gsp_get_st(&original.cpu),
                                     gsp_get_st(&reference.cpu), gsp_get_st(&direct.cpu));
                        return 1;
                    }
                    ++cases;
                }
                if (entry != Entry::velocity) continue;
                // The opponent down (or dead or walking fast): the on-ground path reads the caller's A3/A4.
                const bool onground = variant == 2 || variant == 3 || variant == 4;
                if (onground) {
                    // The X is the table's ground speed either way; the Z scales by MULT only with A3 0x3AD.
                    if (x_velocity[1] != x_velocity[2]) {
                        std::fprintf(stderr, "set_velocities direction %u variant %u: X %08X against %08X with A3 0x3AD/0x3AC\n",
                                     direction, variant, x_velocity[1], x_velocity[2]);
                        return 1;
                    }
                    if (z_velocity[2] == 0) {
                        if (z_velocity[1] != 0) {
                            std::fprintf(stderr, "set_velocities direction %u variant %u: Z %08X of nothing\n",
                                         direction, variant, z_velocity[1]);
                            return 1;
                        }
                        continue;
                    }
                    if (z_velocity[1] != scaled_by_mult(z_velocity[2])) {
                        std::fprintf(stderr, "set_velocities direction %u variant %u: Z %08X, %08X expected of %08X\n",
                                     direction, variant, z_velocity[1], scaled_by_mult(z_velocity[2]), z_velocity[2]);
                        return 1;
                    }
                    ++z_scaled;
                } else {
                    if (x_velocity[1] != x_velocity[2] || z_velocity[1] != z_velocity[2]) {
                        // Not on the ground: set_velocities loads a3/a4 itself, the caller's values cannot matter.
                        std::fprintf(stderr, "set_velocities direction %u variant %u: the caller's A3 changed %08X/%08X of %08X/%08X\n",
                                     direction, variant, x_velocity[1], z_velocity[1], x_velocity[2], z_velocity[2]);
                        return 1;
                    }
                    ++z_ignored;
                }
            }
    }
    std::printf("%u original, reference and direct movement cases matched: %u moving, %u stopped, %u rebounds,"
                " %u backing-up Z scaled with the caller's A3, %u where it cannot matter\n",
                cases, walked, stopped, bounced, z_scaled, z_ignored);
    return walked && stopped && bounced && z_scaled && z_ignored ? 0 : 2;
}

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
    gsp_ram = m.ram.data();
    gsp_set_st(&m.cpu, 0x30);
    m.cpu.r[SP] = eq::sys::STCKST;
    m.cpu.r[A13] = m.symbol("SPRCSTR");
    m.cpu.r[A3] = G::MOVE_UP;
    m.cpu.r[A4] = G::MOVE_DOWN;
    if (!native) return true;
    const auto sym = [&](const char *name) { return m.symbol(name); };
    return register_walk(sym, error) && register_anim(sym, error) && register_images(sym, error) &&
           register_wrestle_leaves(sym, error) && register_mat_sounds(sym, error) && register_sound_effects(sym, error);
}

void configure(machine::Machine &m, Entry entry, uint32_t direction, unsigned variant)
{
    auto *c = &m.cpu;
    const auto fighter = c->r[A13];
    const auto opponent = fighter + eq::mproc::SPRCSIZ;
    const auto character = variant % 9;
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
}

int check_movement()
{
    machine::Machine original, reference, direct;
    std::string error;
    for (auto *m : {&original, &reference, &direct})
        if (!m->init("../../xlat", error)) return 2;
    unsigned cases = 0, stopped = 0, walked = 0, bounced = 0;
    for (auto entry : {Entry::velocity, Entry::walk, Entry::bounce}) {
        const char *name = entry == Entry::velocity ? "set_velocities" :
                           entry == Entry::walk ? "execute_walk" : "bounce_off_ropes";
        for (uint32_t direction = 0; direction < 16; ++direction)
            for (unsigned variant = 0; variant < 9; ++variant) {
                if (entry == Entry::bounce && direction != G::MOVE_LEFT && direction != G::MOVE_RIGHT) continue;
                for (auto *m : {&original, &reference, &direct}) {
                    if (!prepare(*m, m != &original, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
                    configure(*m, entry, direction, variant);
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
                        std::fprintf(stderr, "%s direction %u variant %u failed at %08x\n", name, direction, variant, c->pc);
                        return 1;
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
                    std::fprintf(stderr, "%s direction %u variant %u reference %s direct %s ST %08x/%08x/%08x\n",
                                 name, direction, variant, reference_matches ? "matches" : "differs",
                                 direct_matches ? "matches" : "differs", gsp_get_st(&original.cpu),
                                 gsp_get_st(&reference.cpu), gsp_get_st(&direct.cpu));
                    return 1;
                }
                ++cases;
            }
    }
    std::printf("%u original, reference and direct movement cases matched: %u moving, %u stopped, %u rebounds\n",
                cases, walked, stopped, bounced);
    return walked && stopped && bounced ? 0 : 2;
}

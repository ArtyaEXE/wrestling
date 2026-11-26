#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_climb(const SymbolLookup &, std::string &);
bool register_walk(const SymbolLookup &, std::string &);
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
bool register_anim(const SymbolLookup &, std::string &);
bool register_images(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace R = eq::ring;
namespace G = eq::game;

bool prepare(machine::Machine &m, bool native)
{
    gsp_native_clear();
    if (!m.load_state("ladder.state")) return false;
    gsp_ram = m.ram.data();
    m.cpu.st_rest &= ~GSP_ST_IE;
    m.cpu.r[A13] = m.symbol("SPRCSTR");
    m.cpu.r[A3] = 0x80000043;
    auto sym = [&](const char *name){ return m.symbol(name); };
    std::string error;
    return !native || (register_climb(sym, error) && register_wrestle_leaves(sym, error) && register_walk(sym, error)
                       && register_anim(sym, error) && register_images(sym, error));
}

template<class Setup>
int compare(machine::Machine &a, machine::Machine &b, const char *entry, int index, Setup setup, bool finish_turn = false)
{
    for (auto *m : {&a, &b}) {
        if (!prepare(*m, m == &b)) return 2;
        setup(*m);
        const auto pc = m->symbol(entry);
        if (!call(&m->cpu, pc)) {
            std::fprintf(stderr, "%s %d failed to return at %08x\n", entry, index, m->cpu.pc);
            return m == &a ? 2 : 1;
        }
        if (m == &b && (!gsp_native_find(pc) || !gsp_native_find(pc)->calls)) return 2;
        if (finish_turn) {
            auto *c = &m->cpu;
            const auto callback = rd_long(c, c->r[A13] + P::CODE_ADDR);
            if (callback != m->symbol("__blk204#climb") || !call(c, callback)) return m == &a ? 2 : 1;
            if (m == &b && (!gsp_native_find(callback) || !gsp_native_find(callback)->calls)) return 2;
        }
    }
    if (machine_comparison::same(a, b)) return 0;
    std::fprintf(stderr, "%s case %d status %08x/%08x\n", entry, index, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
    return 1;
}

enum class Edge { top, bottom, left, right };
enum class Case { button, held, short_hold, repeated, wait_turn, turn, attached, running, overhead, alone, busy_slot,
                  uninterruptible, limit, past_limit, negative_limit, past_negative, subpixel, wrong_stick, gap,
                  zombie_roll, already_rolling, callback };
void configure(machine::Machine &m, Edge edge, Case test, unsigned character)
{
    auto *c = &m.cpu;
    const auto p = c->r[A13], opp = p + eq::mproc::SPRCSIZ, table = m.symbol("process_ptrs");
    const bool side = edge == Edge::left || edge == Edge::right;
    const auto face = edge == Edge::right ? G::MOVE_DOWN_RIGHT : G::MOVE_DOWN_LEFT;
    const auto limit = side ? 0x48 : (edge == Edge::top ? 0xc0 : 0x10d);
    int delta = 0;
    if (test == Case::limit || test == Case::past_limit) delta = limit + (test == Case::past_limit);
    if (test == Case::negative_limit || test == Case::past_negative) delta = -limit - (test == Case::past_negative);
    for (unsigned i = 0; i < G::NUM_WRES; ++i) wr_long(c, table + 32*i, 0);
    if (test != Case::alone) wr_long(c, table, opp);
    wr_word(c, table + 32 + P::CLIMBING_THRU, test == Case::busy_slot);
    wr_word(c, opp + P::PLYRMODE, P::MODE_NORMAL);
    wr_word(c, opp + P::PLYR_SIDE, 1);
    wr_word(c, opp + P::INRING, 1);
    wr_word(c, p + P::PLYR_SIDE, 0);
    wr_word(c, p + P::PLYRMODE, test == Case::attached ? P::MODE_ATTACHED : test == Case::running ? P::MODE_RUNNING :
            test == Case::overhead ? P::MODE_OPPOVERHEAD : test == Case::wait_turn ? P::MODE_WAITANIM : P::MODE_NORMAL);
    wr_word(c, p + P::WRESTLERNUM, character);
    wr_word(c, p + P::STATUS_FLAGS, (test == Case::zombie_roll || test == Case::already_rolling) ? 1u << P::B_ZOMBIE : 0);
    wr_long(c, p + P::ANIBASE, test == Case::already_rolling ? rd_long(c, m.symbol("rollthru_top_anims") + 32*character) : 0);
    wr_word(c, p + P::ANIMODE, test == Case::uninterruptible ? 1u << eq::anim::MODE_UNINT_BIT : 0);
    wr_word(c, p + P::CLIMBING_THRU, 0);
    wr_word(c, p + P::FACING_DIR, test == Case::turn ? G::MOVE_UP : face);
    wr_word(c, p + P::BUT_VAL_CUR, test == Case::short_hold || test == Case::held || test == Case::repeated || test == Case::wait_turn ? 0 : 1);
    wr_word(c, m.symbol("PCNT"), 100);
    wr_word(c, p + P::CLIMB_START, test == Case::short_hold ? 80 : 79);
    wr_word(c, p + P::CLIMB_LAST, test == Case::repeated ? 100 :
            test == Case::short_hold || test == Case::held || test == Case::wait_turn ? 99 : 90);
    c->r[A4] = character % 3 == 0 ? 0 : (character % 3 == 1 ? 0x80000000u : 42);
    wr_word(c, p + P::ANI_SPEED, 256);
    const auto z = side ? R::RING_Z_CENTER + delta : edge == Edge::top ? R::RING_TOP : R::RING_BOT;
    wr_long(c, p + P::OBJ_ZPOS, (z << 16) + (test == Case::subpixel));
    wr_word(c, p + P::OBJ_XPOSINT, R::RING_X_CENTER + (side ? (edge == Edge::left ? -250 : 250) : delta));
    if (side) {
        const bool right = edge == Edge::right;
        const auto line = m.symbol(right ? "vln_right_rope" : "vln_left_rope");
        const auto x = rd_word(c, line + 0x40 + 16 * (z - rd_word(c, line + 0x10)));
        wr_word(c, p + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1), x + (test == Case::gap ? (right ? -1 : 1) : 0));
        wr_word(c, p + P::STICK_VAL_CUR, (right != (test == Case::wrong_stick)) ? G::MOVE_RIGHT : G::MOVE_LEFT);
    }
}
} // namespace

int check_exits()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    int index = 0;
    for (unsigned age : {0u, 1u, 2u}) for (unsigned duration : {20u, 21u, 22u})
        for (unsigned tick : {100u, 0u, 0x8000u}) {
            int result = compare(a, b, "idiot_check", ++index, [&](auto &m){
                auto *c = &m.cpu;
                wr_word(c, m.symbol("PCNT"), tick);
                wr_word(c, c->r[A13] + P::CLIMB_START, tick - duration);
                wr_word(c, c->r[A13] + P::CLIMB_LAST, tick - age);
            });
            if (result) return result;
        }
    for (unsigned slot = 0; slot <= G::NUM_WRES; ++slot) {
        int result = compare(a, b, "any_opp_outside", ++index, [&](auto &m){
            auto *c = &m.cpu;
            const auto table = m.symbol("process_ptrs"), p = c->r[A13];
            wr_word(c, p + P::PLYR_SIDE, 0);
            for (unsigned i = 0; i < G::NUM_WRES; ++i) {
                const auto opp = p + (i + 1)*eq::mproc::SPRCSIZ;
                wr_long(c, table + 32*i, i == slot || i%4 ? opp : 0);
                wr_word(c, opp + P::PLYR_SIDE, i == slot || i%4 != 1);
                wr_word(c, opp + P::INRING, i == slot || i%4 != 3);
                wr_word(c, opp + P::PLYRMODE, i != slot && i%4 == 2 ? P::MODE_DEAD : P::MODE_NORMAL);
            }
        });
        if (result) return result;
    }
    for (Edge edge : {Edge::top, Edge::bottom, Edge::left, Edge::right}) {
        const bool side = edge == Edge::left || edge == Edge::right;
        const char *entry = side ? "ck_climb_out_side" : edge == Edge::top ? "ck_climb_out_top" : "ck_climb_out_bot";
        for (Case test : {Case::button, Case::held, Case::short_hold, Case::repeated, Case::wait_turn, Case::turn,
                 Case::attached, Case::running, Case::overhead, Case::alone, Case::busy_slot, Case::uninterruptible,
                 Case::limit, Case::past_limit, Case::negative_limit, Case::past_negative, Case::subpixel,
                 Case::wrong_stick, Case::gap, Case::zombie_roll, Case::already_rolling, Case::callback}) {
            if ((test == Case::zombie_roll || test == Case::already_rolling) && edge != Edge::top) continue;
            if ((test == Case::wait_turn || test == Case::turn || test == Case::busy_slot || test == Case::wrong_stick ||
                 test == Case::gap || test == Case::callback) && !side) continue;
            if (test == Case::subpixel && side) continue;
            for (unsigned character : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u}) {
                if (character && test != Case::button && test != Case::zombie_roll && test != Case::turn) continue;
                int result = compare(a, b, test == Case::callback ? "__blk204#climb" : entry, ++index,
                                     [&](auto &m){ configure(m, edge, test, character); }, test == Case::turn && character != 0);
                if (result) return result;
            }
        }
    }
    std::printf("%d original/native comparisons\n", index);
    return 0;
}

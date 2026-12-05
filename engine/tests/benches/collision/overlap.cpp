#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace wwf::game { bool register_collision(const SymbolLookup &, std::string &); }

int check_overlap()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine original, port, task;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error) ||
        !task.init("../../xlat", error)) return 2;
    for (auto *m : {&port, &task})
        if (!m->bind_process_pool(error) || !m->bind_roster(error) || !m->bind_fighter_motion(error)) return 2;
    const auto blank = original.ram;
    unsigned cases = 0, moved_x = 0, moved_z = 0, stationary = 0;
    for (unsigned state = 0; state < 9; ++state)
        for (int depth : {0, 1, 60, 61, 62, 63})
            for (unsigned sample = 0; sample < 24; ++sample) {
                for (auto *m : {&original, &port, &task}) {
                    m->ram = blank;
                    m->restore_process_pool();
                    m->restore_roster();
                    m->restore_fighter_motion();
                    game_ram_bytes = m->ram.data();
                    gsp_native_clear();
                    auto &c = m->cpu;
                    auto sym = [&](const char *s) { return m->symbol(s); };
                    const auto me = sym("SPRCSTR"), other = me + eq::mproc::SPRCSIZ;
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x77331100 + i;
                    c.r[SP] = eq::sys::STCKST;
                    c.r[A13] = me;
                    gsp_set_st(&c, 0x30);
                    const auto roster = sym("process_ptrs");
                    for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) wr_long(&c, roster + 32*i, 0);
                    unsigned other_slot = 1 + sample % (eq::game::NUM_WRES - 1);
                    wr_long(&c, roster, me);
                    wr_long(&c, roster + 32*other_slot, other);
                    wr_word(&c, me + P::CLOSEST_NUM, other_slot);
                    wr_word(&c, me + P::STATUS_FLAGS, state == 1 ? 1u << P::B_ZOMBIE : 0);
                    wr_word(&c, me + P::PLYRMODE, state == 2 ? P::MODE_RUNNING :
                            state == 3 ? P::MODE_BOUNCING : P::MODE_NORMAL);
                    wr_word(&c, other + P::PLYRMODE, state == 4 || state == 3 ? P::MODE_ONGROUND :
                            state == 5 ? P::MODE_DEAD : P::MODE_NORMAL);
                    wr_word(&c, other + P::ANIMODE, state == 6 ? 1u << eq::anim::MODE_OVERLAP_BIT : 0);
                    wr_long(&c, other + P::ATTACH_PROC, state == 7 ? me : 0);
                    wr_word(&c, me + P::MOVE_DIR, sample % 3 == 0 ? 0 :
                            sample % 3 == 1 ? eq::game::MOVE_UP : eq::game::MOVE_LEFT);
                    for (auto w : {me, other}) {
                        wr_word(&c, w + P::OBJ_XPOSINT, 100);
                        wr_word(&c, w + P::OBJ_ZPOSINT, 200);
                        wr_word(&c, w + P::OBJ_COLLY1, 0);
                        wr_word(&c, w + P::OBJ_COLLY2, 8);
                    }
                    const int x_overlap = sample & 4 ? 32 : 79;
                    const int x_offset = (sample & 8 ? 1 : -1) * (100 - x_overlap);
                    const int z_offset = (sample & 16 ? 1 : -1) * (100 - depth);
                    wr_word(&c, me + P::OBJ_COLLX1, 0);
                    wr_word(&c, me + P::OBJ_COLLX2, 100);
                    wr_word(&c, me + P::OBJ_COLLZ1, 0);
                    wr_word(&c, me + P::OBJ_COLLZ2, 100);
                    wr_word(&c, other + P::OBJ_COLLX1, x_offset);
                    wr_word(&c, other + P::OBJ_COLLX2, x_offset + 100);
                    wr_word(&c, other + P::OBJ_COLLZ1, z_offset);
                    wr_word(&c, other + P::OBJ_COLLZ2, z_offset + 100);
                    if (state == 8) wr_word(&c, other + P::OBJ_COLLY1, 8);
                    const auto target = sym("overlap_collision");
                    if (m != &original && !register_collision(sym, error)) return 2;
                    if (m == &task) {
                        c.r[A13] = 0;
                        separate_colliding_wrestler(&c, me);
                    } else {
                        if (!target || !call(&c, target)) return m == &original ? 2 : 1;
                        if (m == &port && !gsp_native_find(target)->calls) return 2;
                    }
                    if (m == &original) {
                        const bool dx = rd_word(&c, me + P::OBJ_XPOSINT) != 100;
                        const bool dz = rd_word(&c, me + P::OBJ_ZPOSINT) != 200;
                        moved_x += dx;
                        moved_z += dz;
                        stationary += !dx && !dz;
                    }
                }
                // Compare both wrestler records. Only the process locals are saved on the direct path.
                const auto start = (original.symbol("SPRCSTR") - machine::kRamBase) / 8;
                const auto end = start + 2 * eq::mproc::SPRCSIZ / 8;
                const auto matches = [&](const machine::Machine &m) {
                    bool same = true;
                    auto offset = start;
                    m.visit_game_ram(start, end, [&](const void *data, size_t size) {
                        const auto *bytes = static_cast<const uint8_t *>(data);
                        same = same && std::equal(bytes, bytes + size, original.ram.data() + offset);
                        offset += size;
                    });
                    return same;
                };
                if (!matches(port) || !matches(task) ||
                    !std::equal(original.cpu.r, original.cpu.r+32, port.cpu.r) ||
                    !std::equal(original.cpu.r+A8, original.cpu.r+A12, task.cpu.r+A8)) {
                    std::fprintf(stderr, "overlap state %u depth %d sample %u\n", state, depth, sample);
                    return 1;
                }
                ++cases;
            }
    std::printf("%u overlap cases matched through both entries, %u displaced on X, %u on Z, %u stationary\n",
                cases, moved_x, moved_z, stationary);
    return moved_x && moved_z && stationary ? 0 : 2;
}

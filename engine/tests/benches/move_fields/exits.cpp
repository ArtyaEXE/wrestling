#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/fighter_motion.h"
#include "game/lifebar.h"
#include "game/move_dispatch.h"
#include "game/sound_effects.h"
#include "native/native.h"
#include "xlat/eq.h"
#include <array>
#include <cstdlib>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace M = eq::mproc;
namespace G = eq::game;
namespace R = eq::ring;

std::array<uint32_t, 4> observation;

int observe_trap(gsp_t *c)
{
    observation = {c->r[A1], c->r[A2], rd_long(c, c->r[SP] + 128), c->r[SP]};
    return returns(c);
}

bool prepare(machine::Machine &m, bool native, std::string &error)
{
    gsp_native_clear();
    if (!m.load_state("ladder.state")) return false;
    game_ram_bytes = m.ram.data();
    auto &c = m.cpu;
    gsp_set_st(&c, 0xb0000030);
    c.io[0x12] = 0;
    c.r[SP] = eq::sys::STCKST;
    c.r[A13] = m.symbol("SPRCSTR");
    c.r[A12] = c.r[A13] + M::SPRCSIZ - 128;
    auto lookup = [&](const char *name) { return m.symbol(name); };
    return !native || native::register_all(lookup, error);
}

bool execute(gsp_t *c, uint32_t address, bool native)
{
    if (!native) return call(c, address);
    gsp_push(c, kGspBack);
    if (!run_move(c, address)) return false;
    returns(c);
    return c->pc == kGspBack;
}

int check_chain(machine::Machine &a, machine::Machine &b, uint32_t entry, uint32_t end, bool hook, unsigned side)
{
    std::string error;
    std::array<uint32_t, 4> expected{};
    for (auto *m : {&a, &b}) {
        if (!prepare(*m, m == &b, error)) return 2;
        auto &c = m->cpu;
        const auto other = c.r[A13] + M::SPRCSIZ;
        wr_word(&c, c.r[A13] + P::CLOSEST_NUM, side);
        wr_long(&c, m->symbol("process_ptrs") + side * 32, other);
        wr_word(&c, other + P::PLYRMODE, side ? 0xffff : 0x7fff);
        const auto address = m->symbol("ERRORLOG");
        if (hook && !gsp_native_register_entry(address, observe_trap, "observe a JJXM trap")) return 2;
        observation = {};
        const auto traps = c.traps, calls = c.sync_calls, dispatches = c.sync_dispatches;
        if (!execute(&c, entry, m == &b) || c.traps != traps + 1) return 1;
        if (m == &a) expected = observation;
        if (hook && (observation != expected || observation[1] != 9 || observation[2] != end + 16)) return 1;
        if (m == &b && !hook && (c.sync_calls != calls || c.sync_dispatches != dispatches)) return 1;
    }
    if (machine_comparison::same(a, b)) return 0;
    std::fprintf(stderr, "JJXM %08x, diagnostic hook %d, side %u\n", entry, hook, side);
    return 1;
}

int check_pin_escape(machine::Machine &a, machine::Machine &b, const char *label,
                     unsigned count, unsigned buttons, unsigned slot)
{
    std::string error;
    const auto presses = buttons == 0 ? 0u : buttons == 1 ? 1u : 3u;
    const bool escaped = count + presses >= 50;
    for (auto *m : {&a, &b}) {
        if (!prepare(*m, m == &b, error)) return 2;
        auto &c = m->cpu;
        const auto p = c.r[A13], pinner = p + M::SPRCSIZ;
        const auto table = m->symbol("process_ptrs");
        for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) wr_long(&c, table + i * 32, 0);
        wr_long(&c, table, p);
        wr_long(&c, table + slot * 32, pinner);
        wr_word(&c, p + P::BUCKOFF_COUNT, count);
        wr_word(&c, p + P::BUT_VAL_DOWN, buttons);
        wr_word(&c, p + P::PLYRMODE, P::MODE_DEAD);
        wr_word(&c, p + P::PLYR_SIDE, 0);
        wr_word(&c, p + P::PLYRNUM, 0);
        wr_word(&c, p + P::WRESTLERNUM, 0);
        wr_word(&c, p + P::ANI_SPEED, 256);
        wr_long(&c, m->symbol("speed_adjustment"), 0x10000);
        wr_word(&c, m->symbol("life_data") + eq::lifebar_asm::PLT_LIFE, 0);
        wr_word(&c, pinner + P::WRESTLERNUM, slot);
        wr_long(&c, p + P::STATUS_FLAGS, P::M_DO_BUCKOFF | P::M_PINNED);
        wr_long(&c, pinner + P::STATUS_FLAGS, P::M_DID_PIN | (slot == 6 ? P::M_DID_RAISEARM : 0));
        c.r[A0] = buttons;
        c.r[A1] = 0;
        const auto calls = c.sync_calls;
        if (!execute(&c, m->symbol(label), m == &b) || (m == &b && c.sync_calls != calls) ||
            rd_word(&c, p + P::BUCKOFF_COUNT) != count + presses ||
            rd_word(&c, p + P::PLYRMODE) != (escaped ? P::MODE_ONGROUND : P::MODE_DEAD)) {
            std::fprintf(stderr, "pin escape %s, count %u -> %u, buttons %u, slot %u, native %d, mode %u, fault %08x\n",
                         label, count, rd_word(&c, p + P::BUCKOFF_COUNT), buttons, slot, m == &b,
                         rd_word(&c, p + P::PLYRMODE), c.fault_pc);
            return 1;
        }
    }
    if (machine_comparison::same(a, b)) return 0;
    std::fprintf(stderr, "pin escape %s, count %u, buttons %u, slot %u, status %08x/%08x\n",
                 label, count, buttons, slot, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
    return 1;
}

int check_fighter_controls(machine::Machine &a, machine::Machine &b)
{
    const auto roster = a.symbol("__blk488#code_addr");
    if (!roster) return 2;
    game_ram_bytes = a.ram.data();
    const auto erase = [&](uint32_t address, size_t bytes) {
        const auto offset = (address - machine::kRomBase) / 8;
        if (address < machine::kRomBase || offset + bytes > b.rom.size()) return false;
        std::fill_n(b.rom.begin() + offset, bytes, 0);
        return true;
    };
    if (!erase(roster, 9 * sizeof(uint32_t))) return 2;
    unsigned slots = 0, cases = 0;
    std::string error;
    const auto setup = [&](machine::Machine &m, unsigned character, uint32_t mode, unsigned side) {
        auto &c = m.cpu;
        const auto p = c.r[A13] += side * M::SPRCSIZ;
        c.r[A12] += side * M::SPRCSIZ;
        wr_word(&c, m.symbol("HALT"), 0);
        wr_word(&c, m.symbol("in_finish_move"), 1);
        wr_long(&c, p + P::SPECIAL_MOVE_ADDR, 0);
        wr_word(&c, p + P::WRESTLERNUM, character);
        wr_word(&c, p + P::PLYRNUM, side);
        wr_word(&c, p + P::PLYRMODE, mode);
        wr_word(&c, p + P::ANIMODE, eq::anim::MODE_UNINT);
        for (auto field : {P::BUT_VAL_CUR, P::BUT_VAL_DOWN, P::BUT_VAL_UP, P::STICK_VAL_CUR})
            wr_word(&c, p + field, 0);
    };
    for (unsigned character = 0; character < 9; ++character) {
        game_ram_bytes = a.ram.data();
        const auto entry = rd_long(&a.cpu, roster + 32 * character);
        if (character == 7) {
            if (entry) return 2;
            continue;
        }
        const auto *routes = find_fighter_modes(entry);
        if (!routes || routes->character != character || !erase(routes->source_table, routes->modes.size() * 4)) return 2;
        for (unsigned mode = 0; mode < routes->modes.size(); ++mode) {
            const auto &route = routes->modes[mode];
            if (route.address != rd_long(&a.cpu, routes->source_table + 32 * mode)) return 1;
            if (route.action == FighterModeAction::idle && !erase(route.address, 2)) return 2;
            ++slots;
        }
        for (uint32_t mode : {P::MODE_NORMAL, P::MODE_INAIR, P::MODE_WAITANIM}) for (unsigned side : {0u, 1u}) {
            for (auto *m : {&a, &b}) {
                if (!prepare(*m, true, error)) return 2;
                setup(*m, character, mode, side);
                const auto pc = m->symbol("move_wrestler");
                const auto calls = m->cpu.sync_calls;
                if (!call(&m->cpu, pc) || m->cpu.sync_calls != calls + 1) return 1;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "fighter %u mode %u player %u differs with control tables erased\n",
                             character, mode, side);
                return 1;
            }
            ++cases;
        }
    }
    if (!prepare(b, false, error)) return 2;
    setup(b, 0, P::MODE_INAIR, 0);
    if (call(&b.cpu, b.symbol("move_wrestler")) || !b.cpu.stop) return 1;
    std::printf("%u fighter mode slots matched ROM, %u dispatches matched with both tables and idle entries erased\n",
                slots, cases);
    return 0;
}
int check_leaf_answers(machine::Machine &a, machine::Machine &b)
{
    std::string error;
    unsigned cases = 0;
    // Each machine runs right after its own prepare: the native table is global, and preparing the C++
    // side first would make the translated side dispatch to the C++ entries.
    // ck_ignore answers in the carry (set: ignore the button). The mv_tbl entry for the wrestler's next
    // facing picks the move-direction bit, so the seed covers both answers.
    for (unsigned facing = 0; facing < 4; ++facing) for (bool ignore : {false, true}) {
        bool answer = false;
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            const auto p = c.r[A13];
            const auto bit = rd_long(&c, m->symbol("mv_tbl") + 32 * facing) & 31;
            wr_word(&c, p + P::NEW_FACING_DIR, facing);
            wr_word(&c, p + P::MOVE_DIR, ignore ? 1u << bit : 0u);
            if (m == &a) {
                if (!call(&c, m->symbol("ck_ignore"))) {
                    std::fprintf(stderr, "ck_ignore: the translated routine did not return (pc %08x, fault %s)\n",
                                 c.pc, c.fault);
                    return 2;
                }
            } else {
                answer = ck_ignore(&c);
            }
        }
        if (answer != bool(a.cpu.c) || answer != ignore) {
            std::fprintf(stderr, "ck_ignore facing %u ignored %d: answer %d, translated carry %d\n",
                         facing, ignore, answer, a.cpu.c);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "ck_ignore facing %u ignored %d: status %08x/%08x\n", facing, ignore,
                         gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
            return 1;
        }
        ++cases;
    }
    // keep_attached leaves the flags the flows test with jrnz "still attached" (Z clear). A holder link
    // and a non-zero position answer true; clearing ATTACH_PROC answers false.
    // keep_attached leaves the flags the flows test with jrnz "still attached" (Z clear). The link alone is not
    // the answer: the Z comes from the final X add, so a held one whose X lands on zero is released.
    for (const auto &[attached, x] : {std::pair<bool, uint32_t>{false, 0u},
                                      std::pair<bool, uint32_t>{true, 0x00100000u},
                                      std::pair<bool, uint32_t>{true, 0u}}) {
        bool answer = false;
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            const auto held = c.r[A13], holder = held + M::SPRCSIZ;
            wr_long(&c, held + P::ATTACH_PROC, attached ? holder : 0u);
            if (attached) {
                wr_long(&c, holder + P::ATTACH_PROC, held);
                wr_long(&c, holder + P::OBJ_XPOS, x);
                wr_word(&c, holder + P::ATTACH_XOFF, 0);
            }
            if (m == &a) {
                if (!call(&c, m->symbol("keep_attached"))) {
                    std::fprintf(stderr, "keep_attached: the translated routine did not return (pc %08x, fault %s)\n",
                                 c.pc, c.fault);
                    return 2;
                }
            } else {
                answer = keep_attached(&c);
            }
        }
        const bool expected = attached && x != 0;
        if (answer != !a.cpu.z || answer != expected) {
            std::fprintf(stderr, "keep_attached attached %d x %08x: answer %d, translated Z %d\n",
                         attached, x, answer, a.cpu.z);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "keep_attached attached %d x %08x\n", attached, x);
            return 1;
        }
        ++cases;
    }
    // The two neighbouring pin checks must leave the same flags the translated routines leave.
    for (const auto &[entry, direct] : {std::pair<const char *, bool (*)(gsp_t *)>{"ck_teammate_pin", ck_teammate_pin},
                                        std::pair<const char *, bool (*)(gsp_t *)>{"raisearm_check", raisearm_check}}) {
        bool answer = false;
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            if (m == &a) {
                if (!call(&m->cpu, m->symbol(entry))) {
                    std::fprintf(stderr, "%s: the translated routine did not return (pc %08x, fault %s)\n",
                                 entry, m->cpu.pc, m->cpu.fault);
                    return 2;
                }
            } else {
                answer = direct(&m->cpu);
            }
        }
        if (answer != bool(a.cpu.c)) {
            std::fprintf(stderr, "%s: answer %d, translated carry %d\n", entry, answer, a.cpu.c);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "%s: status %08x/%08x\n", entry, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u leaf answers matched the carry and Z the translated routines leave\n", cases);
    return 0;
}

int check_flow_answers(machine::Machine &a, machine::Machine &b)
{
    // FFB13190 answers with the carry of "counter + 1 < 0x19" at the comparison; the B90 load
    // reuses A0 afterwards. The answer must be frozen at the comparison: recomputing it at the
    // return once answered 0 where the original answered 1 (and vice versa).
    std::string error;
    unsigned cases = 0;
    for (const uint32_t counter : {0x16u, 0x17u, 0x18u}) for (const uint32_t b90 : {0x10u, 0x30u}) {
        bool answer[2] = {};
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            wr_long(&c, c.r[A13] + 0x7C0, counter);
            wr_long(&c, c.r[A13] + 0xB90, b90);
            if (m == &a) {
                if (!call(&c, 0xFFB13190u)) return 2;
                answer[0] = c.c != 0;
            } else {
                gsp_push(&c, kGspBack);
                if (!run_move_answer(&c, 0xFFB13190u, answer[1]) || !returns(&c) || c.pc != kGspBack) return 2;
            }
        }
        if (answer[0] != answer[1]) {
            std::fprintf(stderr, "flow 00013190 counter %u b90 %02x: carry %d, explicit answer %d\n",
                         counter, b90, answer[0], answer[1]);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "flow 00013190 counter %u b90 %02x\n", counter, b90);
            return 1;
        }
        ++cases;
    }
    // FFA017C0: the button action changes the carry; the flow's answer is the selected action's answer,
    // not the value from before the selection.
    for (const uint32_t button : {0u, 1u, 2u}) for (const uint32_t carry_in : {0u, 1u}) {
        bool answer[2] = {};
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            wr_long(&c, c.r[A13] + 0x460, 0);
            wr_long(&c, c.r[A13] + 0x660, 0);
            wr_long(&c, c.r[A13] + 0xBC0, 0x0C);
            wr_long(&c, c.r[A13] + 0x4B0, 0);
            wr_long(&c, c.r[A13] + 0xAB0, 0);
            wr_long(&c, c.r[A13] + 0xBA0, button);
            c.c = static_cast<uint8_t>(carry_in);
            if (m == &a) {
                if (!call(&c, 0xFFA017C0u)) return 2;
                answer[0] = c.c != 0;
            } else {
                gsp_push(&c, kGspBack);
                if (!run_move_answer(&c, 0xFFA017C0u, answer[1]) || !returns(&c) || c.pc != kGspBack) return 2;
            }
        }
        if (answer[0] != answer[1]) {
            std::fprintf(stderr, "flow 00017C0 button %u carry-in %u: carry %d, explicit answer %d\n",
                         button, carry_in, answer[0], answer[1]);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "flow 00017C0 button %u carry-in %u\n", button, carry_in);
            return 1;
        }
        ++cases;
    }
    std::printf("%u flow answers matched the translated carry after a register was reused\n", cases);
    return 0;
}

int check_rope_flow_answers(machine::Machine &a, machine::Machine &b)
{
    // FF9FAD10 climbs at the two turnbuckles and requests the announcer comment; outside a corner
    // the climb is declined. The comment queue changes the carry, so the flow's answer is the value
    // after the comment, not the one saved before it.
    std::string error;
    unsigned cases = 0;
    for (const bool right : {false, true}) for (const bool at_corner : {false, true}) {
        bool answer[2] = {};
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            const auto p = c.r[A13], opponent = p + M::SPRCSIZ;
            const auto table = m->symbol("process_ptrs");
            for (unsigned i = 0; i < G::NUM_WRES; ++i) wr_long(&c, table + 32 * i, 0);
            wr_long(&c, table, p);
            wr_long(&c, table + 32, opponent);
            wr_word(&c, p + P::PLYRNUM, 0);
            wr_word(&c, p + P::WRESTLERNUM, 5);
            wr_word(&c, opponent + P::PLYRMODE, P::MODE_NORMAL);
            wr_word(&c, p + P::PLYRMODE, P::MODE_NORMAL);
            wr_word(&c, p + P::INRING, 0);
            wr_word(&c, p + P::FACING_DIR, G::MOVE_DOWN);
            wr_word(&c, p + P::ANIMODE, 0);
            wr_word(&c, p + P::ANI_SPEED, 256);
            wr_word(&c, p + P::OBJ_XPOSINT, R::RING_X_CENTER + (right ? 250 : -250));
            const auto z = R::RING_TOP + (at_corner ? 5 : 6);
            wr_long(&c, p + P::OBJ_ZPOS, z << 16);
            const auto line = m->symbol(right ? "vln_right_rope" : "vln_left_rope");
            const auto edge = rd_word(&c, line + 64 + 16 * (z - rd_word(&c, line + 16)));
            wr_word(&c, p + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1), edge + (right ? -5 : 5));
            wr_word(&c, p + 0x660, 0);
            wr_word(&c, p + 0xb90, 0);
            wr_word(&c, p + 0xba0, 0);
            wr_word(&c, p + 0xbc0, right ? G::MOVE_UP_RIGHT : G::MOVE_UP_LEFT);
            if (m == &a) {
                if (!call(&c, 0xFF9FAD10u)) return 2;
                answer[0] = c.c != 0;
            } else {
                gsp_push(&c, kGspBack);
                if (!run_move_answer(&c, 0xFF9FAD10u, answer[1]) || !returns(&c) || c.pc != kGspBack) return 2;
            }
        }
        if (answer[0] != answer[1]) {
            std::fprintf(stderr, "flow 09FAD10 right %d corner %d: carry %d, explicit answer %d\n",
                         int(right), int(at_corner), answer[0], answer[1]);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "flow 09FAD10 right %d corner %d\n", int(right), int(at_corner));
            return 1;
        }
        ++cases;
    }
    std::printf("%u rope-comment flow answers matched the translated carry at both corners and outside\n", cases);
    return 0;
}

int check_anim_answers(machine::Machine &a, machine::Machine &b)
{
    // FF9F4AE0 ends with a first-frame animation start; the answer is the frame's computed carry bit and
    // must not depend on the carry entering the flow.
    std::string error;
    unsigned cases = 0;
    for (const uint32_t carry_in : {0u, 1u}) {
        bool answer[2] = {};
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            wr_word(&c, c.r[A13] + 0x660, 0);
            wr_long(&c, c.r[A13] + 0xCD0, 0);
            wr_long(&c, 0x010F22A0, 0x10);
            c.c = static_cast<uint8_t>(carry_in);
            if (m == &a) {
                if (!call(&c, 0xFF9F4AE0u)) return 2;
                answer[0] = c.c != 0;
            } else {
                gsp_push(&c, kGspBack);
                if (!run_move_answer(&c, 0xFF9F4AE0u, answer[1]) || !returns(&c) || c.pc != kGspBack) return 2;
            }
        }
        if (answer[0] != answer[1]) {
            std::fprintf(stderr, "flow 09F4AE0 carry-in %u: carry %d, explicit answer %d\n",
                         carry_in, answer[0], answer[1]);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "flow 09F4AE0 carry-in %u\n", carry_in);
            return 1;
        }
        ++cases;
    }
    std::printf("%u animation-start answers matched the translated carry with both incoming values\n", cases);
    return 0;
}

int check_setmode_answers(machine::Machine &a, machine::Machine &b)
{
    // FFA066F0 compares before SETMODE and exits with its answer: the macro computes a new carry
    // (cmpi mode_dead), and the pop restores N/Z from A0 (two values cover both computed answers).
    std::string error;
    unsigned cases = 0;
    for (const uint32_t distance : {0x50000u, 0x70000u}) {
        bool answer[2] = {};
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            wr_long(&c, c.r[A13] + 0x140, distance);
            wr_word(&c, c.r[A13] + 0x780, 0x10);
            if (m == &a) {
                if (!call(&c, 0xFFA066F0u)) return 2;
                answer[0] = c.c != 0;
            } else {
                gsp_push(&c, kGspBack);
                if (!run_move_answer(&c, 0xFFA066F0u, answer[1]) || !returns(&c) || c.pc != kGspBack) return 2;
            }
        }
        if (answer[0] != answer[1]) {
            std::fprintf(stderr, "flow 0A066F0 distance %05x: carry %d, explicit answer %d\n",
                         distance, answer[0], answer[1]);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "flow 0A066F0 distance %05x: status %08x/%08x A0 %08x/%08x\n",
                         distance, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu), a.cpu.r[A0], b.cpu.r[A0]);
            return 1;
        }
        ++cases;
    }
    std::printf("%u mode-change answers kept the translated carry\n", cases);
    return 0;
}

int check_wait_answers(machine::Machine &a, machine::Machine &b)
{
    // 0xFFA061D0 is a WAIT_ANIMATION flow. The answer must be the flag left after the resume (or its
    // handler) finishes, not the resume's own success bool; the exit handlers, the ended mode and both
    // incoming flags cover the paths.
    std::string error;
    unsigned returned = 0, differences = 0;
    for (const auto name : fighter_animation_exit_symbols)
        for (const bool ended : {false, true}) for (const bool incoming : {false, true}) {
            bool answer[2] = {};
            bool done = true;
            for (auto *m : {&a, &b}) {
                if (!prepare(*m, m == &b, error)) return 2;
                auto &c = m->cpu;
                c.c = static_cast<uint8_t>(incoming);
                const auto p = c.r[A13];
                const auto handler = m->symbol(name);
                if (!handler) return 2;
                wr_word(&c, p + P::WRESTLERNUM, eq::sound_h::W_BAMBAM);
                wr_word(&c, p + P::PLYRMODE, P::MODE_WAITANIM);
                wr_word(&c, p + P::ANI_SPEED, 256);
                wr_word(&c, p + P::ANIMODE, ended ? 1u << eq::anim::MODE_END_BIT : 0u);
                wr_long(&c, p + P::CODE_ADDR, handler);
                if (m == &a) {
                    if (!call(&c, 0xFFA061D0u)) { done = false; break; }
                    answer[0] = c.c != 0;
                } else {
                    gsp_push(&c, kGspBack);
                    if (!run_move_answer(&c, 0xFFA061D0u, answer[1]) || !returns(&c) || c.pc != kGspBack) {
                        done = false;
                        break;
                    }
                }
            }
            if (!done) {
                std::fprintf(stderr, "wait %s ended %d in %d: the flow did not finish\n", name, int(ended),
                             int(incoming));
                ++differences;
                continue;
            }
            ++returned;
            if (answer[0] != answer[1]) {
                std::fprintf(stderr, "wait %s ended %d in %d: carry %d, answer %d\n", name, int(ended),
                             int(incoming), answer[0], answer[1]);
                ++differences;
                continue;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "wait %s ended %d in %d\n", name, int(ended), int(incoming));
                ++differences;
            }
        }
    std::printf("%u wait-animation answers matched the translated carry\n", returned);
    return differences ? 1 : 0;
}

int check_framed_answers(machine::Machine &a, machine::Machine &b)
{
    // The answer travels through call_cpp with std::ref: its return word is visible to the sound-board
    // interface (stack pointer at each byte), and the caller's variable gets the helper's answer. Both
    // the audible and the muted variants count: muted returns 0 and writes nothing.
    std::string error;
    unsigned errors = 0, comparisons = 0;
    for (const uint32_t address : {0xFFB64740u, 0xFFB64830u}) for (const bool muted : {false, true}) {
        sound_bench::Output traffic[2];
        bool answer[2] = {};
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            sound_bench::prepare(*m);
            wr_word(&c, m->symbol("SOUNDSUP"), muted ? 1 : 0);
            traffic[m == &b].attach(*m);
            wr_word(&c, c.r[A13] + 0x470, 4);
            c.r[A0] = 3;
            c.r[A2] = 0;
            c.r[A3] = 0;
            if (m == &a) {
                if (!call(&c, address)) {
                    std::fprintf(stderr, "framed %08X muted %d: the original stopped\n", address, int(muted));
                    return 2;
                }
                answer[0] = c.c != 0;
            } else {
                gsp_push(&c, kGspBack);
                if (!run_move_answer(&c, address, answer[1]) || !returns(&c) || c.pc != kGspBack) {
                    std::fprintf(stderr, "framed %08X muted %d: the flow did not return\n", address, int(muted));
                    return 2;
                }
            }
        }
        ++comparisons;
        const bool writes_ok = muted
            ? (traffic[0].writes.empty() && traffic[1].writes.empty())
            : (!traffic[0].writes.empty() && !traffic[1].writes.empty() && traffic[0].writes == traffic[1].writes);
        if (!writes_ok || answer[0] != answer[1] || (muted && answer[0])) {
            std::fprintf(stderr, "framed %08X muted %d: answer %d/%d, writes %zu/%zu\n", address, int(muted),
                         answer[0], answer[1], traffic[0].writes.size(), traffic[1].writes.size());
            ++errors;
        } else if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "framed %08X muted %d: state differs\n", address, int(muted));
            ++errors;
        }
        for (auto *m : {&a, &b}) {
            m->user = nullptr;
            m->sound_byte = nullptr;
        }
    }
    // The by-value call_cpp copy: std::ref makes the caller's variable receive the helper's answer.
    if (!prepare(b, true, error)) return 2;
    sound_bench::prepare(b);
    b.cpu.r[A0] = 0x3c;
    b.cpu.r[A3] = 0;
    bool answer = false;
    if (!call_cpp<play_sound_effect_answer>(&b.cpu, {}, 1, std::ref(answer))) return 2;
    if (answer != (b.cpu.c != 0)) {
        std::fprintf(stderr, "direct call_cpp: published carry %d, caller answer %d\n", int(b.cpu.c), int(answer));
        ++errors;
    }
    std::printf("%u framed answers matched the original sound-board stack, bytes and muted value\n", comparisons);
    return errors ? 1 : 0;
}

int check_incoming_answers(machine::Machine &a, machine::Machine &b)
{
    // Seven flows whose exit answer is the incoming flag or a called helper's carry: the setup from the
    // independent probe; both incoming values and the full state are compared.
    std::string error;
    unsigned cases = 0, differences = 0;
    for (const uint32_t address : {0xFFA203E0u, 0xFFB1A2E0u, 0xFFB1A790u, 0xFFB1A850u, 0xFFB22F30u,
                                   0xFFB62130u, 0xFFB62180u})
        for (const bool incoming : {false, true}) {
            bool answer[2] = {};
            for (auto *m : {&a, &b}) {
                if (!prepare(*m, m == &b, error)) return 2;
                auto &c = m->cpu;
                const auto p = c.r[A13], other = p + M::SPRCSIZ;
                c.c = static_cast<uint8_t>(incoming);
                c.r[A0] = other;
                c.r[A1] = 0x46;
                c.r[A2] = other;
                c.r[A10] = other;
                wr_word(&c, p + P::PLYRNUM, 0);
                wr_word(&c, other + P::PLYRNUM, 0);
                wr_word(&c, m->symbol("life_data") + eq::lifebar_asm::PLT_LIFE, 0);
                wr_word(&c, p + P::ANIMODE, 0);
                wr_word(&c, p + 0x860, 0);
                wr_long(&c, p + 0x3e0, address == 0xFFB22F30u ? other : 0);
                wr_long(&c, p + 0x4e0, other);
                wr_word(&c, p + 0x110, 0);
                wr_word(&c, other + 0x110, 0);
                wr_long(&c, p + 0x500, other);
                if (m == &a) {
                    if (!call(&c, address)) {
                        std::fprintf(stderr, "incoming %08X: the original stopped\n", address);
                        return 2;
                    }
                    answer[0] = c.c != 0;
                } else {
                    gsp_push(&c, kGspBack);
                    if (!run_move_answer(&c, address, answer[1]) || !returns(&c) || c.pc != kGspBack) {
                        std::fprintf(stderr, "incoming %08X: the flow did not return\n", address);
                        return 2;
                    }
                }
            }
            ++cases;
            if (answer[0] != answer[1]) {
                std::fprintf(stderr, "incoming %08X in %d: carry %d, answer %d\n", address, int(incoming),
                             answer[0], answer[1]);
                ++differences;
            } else if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "incoming %08X in %d: state differs\n", address, int(incoming));
                ++differences;
            }
        }
    std::printf("%u incoming-answer cases matched the translated carry\n", cases);
    return differences ? 1 : 0;
}

int check_final_answers(machine::Machine &a, machine::Machine &b)
{
    std::string error;
    unsigned cases = 0;
    // The eight local block handlers answer in the carry: the control word picks the normal exit (cleared)
    // or the shared SETC rule (set). One contract, eight fighters, both answers.
    for (const uint32_t handler : {0xFF9FCB40u, 0xFFA12B00u, 0xFFA29D20u, 0xFFA41720u, 0xFFA56300u,
                                   0xFFA6E9D0u, 0xFFA85B00u, 0xFFA9C020u})
        for (bool alternative : {false, true}) {
            bool carry[2] = {};
            for (auto *m : {&a, &b}) {
                if (!prepare(*m, m == &b, error)) return 2;
                wr_word(&m->cpu, 0x0110D5D0u, alternative);
                const bool ok = m == &a ? call(&m->cpu, handler) : execute(&m->cpu, handler, true);
                if (!ok) {
                    std::fprintf(stderr, "local handler %08X alternative %d: no return (fault %s)\n",
                                 handler, alternative, m->cpu.fault);
                    return 2;
                }
                carry[m == &b] = m->cpu.c != 0;
            }
            if (carry[0] != alternative || carry[1] != alternative) {
                std::fprintf(stderr, "local handler %08X alternative %d: carry %d/%d\n", handler, alternative,
                             carry[0], carry[1]);
                return 1;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "local handler %08X alternative %d\n", handler, alternative);
                return 1;
            }
            ++cases;
        }
    // is_8_on_1: the belt and the last ladder slot select both answers of the ladder comparison.
    {
        const auto belt = a.symbol("belt_type"), current = a.symbol("CURRENT_LADDER");
        const auto last = a.symbol("LADDER") + (eq::progress_asm::FINAL_BATTLE - 1) * 32;
        for (bool belt_on : {false, true}) for (bool equal : {false, true}) {
            bool answer = false;
            for (auto *m : {&a, &b}) {
                if (!prepare(*m, m == &b, error)) return 2;
                wr_word(&m->cpu, belt, belt_on ? 1 : 0);
                wr_long(&m->cpu, current, equal ? last : last + 32);
                if (m == &a) {
                    if (!call(&m->cpu, m->symbol("is_8_on_1"))) return 2;
                } else if (!check_move_eight_on_one(&m->cpu, answer)) {
                    return 2;
                }
            }
            const bool expected = belt_on && equal;
            if (answer != expected || bool(a.cpu.c) != expected) {
                std::fprintf(stderr, "is_8_on_1 belt %d equal %d: answer %d, translated carry %d\n",
                             belt_on, equal, answer, a.cpu.c);
                return 1;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "is_8_on_1 belt %d equal %d\n", belt_on, equal);
                return 1;
            }
            ++cases;
        }
    }
    // CHECK_COMBO_GO: the meter against 16 (or 0 with instant combos) covers below, at and above the threshold.
    for (unsigned meter : {15u, 16u, 17u}) for (bool instant_on : {false, true}) {
        bool answer = false;
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            const auto fighter = c.r[A13];
            wr_word(&c, fighter + P::PLYRNUM, 0);
            wr_word(&c, m->symbol("life_data") + eq::lifebar_asm::PLT_COMBO_SIZE, meter);
            wr_word(&c, m->symbol("instant_combos_on"), instant_on ? 1 : 0);
            wr_word(&c, m->symbol("royal_rumble"), 0);
            c.r[A8] = fighter;
            if (m == &a) {
                if (!call(&c, m->symbol("CHECK_COMBO_GO"))) return 2;
            } else {
                answer = check_combo_meter(&c);
            }
        }
        const bool expected = meter >= (instant_on ? 0u : 16u);
        if (answer != expected || bool(!(a.cpu.n ^ a.cpu.v)) != expected) {
            std::fprintf(stderr, "CHECK_COMBO_GO meter %u instant %d: answer %d, translated carry %d\n",
                         meter, instant_on, answer, a.cpu.c);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "CHECK_COMBO_GO meter %u instant %d\n", meter, instant_on);
            return 1;
        }
        ++cases;
    }
    // RNDPER: one draw at the caller's stack depth. The first run reads the roll, then the threshold is set
    // one below, at and one above it: the at-the-threshold case is a failure (cc2 tests the borrow or zero).
    {
        const auto rand_addr = a.symbol("RAND");
        if (!prepare(a, false, error)) return 2;
        wr_long(&a.cpu, rand_addr, 0x12345678u);
        a.cpu.r[A0] = 500;
        if (!call(&a.cpu, a.symbol("RNDPER"))) return 2;
        const auto roll = a.cpu.r[A0];
        for (int delta : {-1, 0, 1}) {
            bool success = false;
            for (auto *m : {&a, &b}) {
                if (!prepare(*m, m == &b, error)) return 2;
                wr_long(&m->cpu, rand_addr, 0x12345678u);
                m->cpu.r[A0] = static_cast<uint32_t>(static_cast<int64_t>(roll) + delta);
                if (m == &a) {
                    if (!call(&m->cpu, m->symbol("RNDPER"))) return 2;
                } else if (!roll_move_chance(&m->cpu, success)) {
                    return 2;
                }
            }
            const bool expected = delta > 0;
            if (success != expected || (!a.cpu.c && !a.cpu.z) != expected) {
                std::fprintf(stderr, "RNDPER roll %u delta %d: success %d, translated flags C %d Z %d\n",
                             roll, delta, success, a.cpu.c, a.cpu.z);
                return 1;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "RNDPER roll %u delta %d\n", roll, delta);
                return 1;
            }
            ++cases;
        }
    }
    // get_health: the Z the callers test is "the health left in a0 is not zero".
    for (unsigned health : {0u, 100u}) {
        bool answer = false;
        for (auto *m : {&a, &b}) {
            if (!prepare(*m, m == &b, error)) return 2;
            auto &c = m->cpu;
            c.r[A1] = 0;
            wr_word(&c, m->symbol("life_data") + eq::lifebar_asm::PLT_LIFE, health);
            if (m == &a) {
                if (!call(&c, m->symbol("get_health"))) return 2;
            } else {
                answer = get_health(&c);
            }
        }
        const bool expected = health != 0;
        if (answer != expected || bool(!a.cpu.z) != expected) {
            std::fprintf(stderr, "get_health %u: answer %d, translated Z %d\n", health, answer, a.cpu.z);
            return 1;
        }
        if (!machine_comparison::same(a, b)) {
            std::fprintf(stderr, "get_health %u\n", health);
            return 1;
        }
        ++cases;
    }
    std::printf("%u final answers matched their translated branch and flags\n", cases);
    return 0;
}
}  // namespace

int main(int argc, char **argv)
{
    machine::Machine a, b;
    std::string error;
    if (argc < 2 || !a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (const auto code = check_leaf_answers(a, b)) return code;
    if (const auto code = check_flow_answers(a, b)) return code;
    if (const auto code = check_rope_flow_answers(a, b)) return code;
    if (const auto code = check_anim_answers(a, b)) return code;
    if (const auto code = check_setmode_answers(a, b)) return code;
    if (const auto code = check_wait_answers(a, b)) return code;
    if (const auto code = check_framed_answers(a, b)) return code;
    if (const auto code = check_incoming_answers(a, b)) return code;
    if (const auto code = check_final_answers(a, b)) return code;
    for (int i = 1; i < argc; ++i) {
        char *separator = nullptr;
        const auto entry = std::strtoul(argv[i], &separator, 16);
        if (*separator != ':') return 2;
        const auto end = std::strtoul(separator + 1, nullptr, 16);
        for (bool hook : {false, true}) for (unsigned side : {0u, 1u})
            if (const auto code = check_chain(a, b, entry, end, hook, side)) return code;
    }
    unsigned cases = 0;
    for (const auto *label : {"__blk592#count_btns", "__blk592#lp0"})
        for (auto count : {0u, 46u, 47u, 48u, 49u, 50u})
            for (auto buttons : {0u, 1u, 21u}) for (auto slot : {1u, 6u}) {
                if (const auto code = check_pin_escape(a, b, label, count, buttons, slot)) return code;
                ++cases;
            }
    std::printf("%d JJXM chains matched on both sides with and without a diagnostic hook\n", argc - 1);
    std::printf("%u pin escape branches matched at and around the threshold\n", cases);
    return check_fighter_controls(a, b);
}

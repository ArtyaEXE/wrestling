#include "../machine_compare.h"
#include "native/native.h"
#include "xlat/eq.h"
#include <array>
#include <cstdlib>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace M = eq::mproc;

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
    gsp_ram = m.ram.data();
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
}

int main(int argc, char **argv)
{
    machine::Machine a, b;
    std::string error;
    if (argc < 2 || !a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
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
}

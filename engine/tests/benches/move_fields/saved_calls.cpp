#include "../machine_compare.h"
#include "../process_pool.h"
#include "../sound_writes.h"
#include "game/announcer_queue.h"
#include "game/lifebar.h"
#include "native/native.h"
#include <cstdlib>
#include <string_view>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;

enum class ReversalCase { normal, invalid_fighter, pool_fault };

int stop_on_diagnostic(gsp_t *c)
{
    gsp_unimplemented(c, c->pc, "bench error handler");
    return 1;
}

bool reversal_with_guest_save(gsp_t *c)
{
    save_register(c, c->r[A8]);
    set_result_flags(c, c->r[A8] = c->r[A13]);
    if (!announce_hold_reversal(c) || !call_cpp<show_hold_reversal>(c)) return false;
    c->r[A8] = restore_register(c);
    return true;
}

bool compare_effect(machine::Machine &original, machine::Machine &port, std::string &error, std::string_view effect,
                    uint32_t begin, uint32_t end, uint32_t operand, unsigned variant, ReversalCase test)
{
    const bool fault = test != ReversalCase::normal;
    const unsigned side = variant & 1u;
    const bool sound_active = (variant & 2u) != 0;
    const bool narrow = effect == "award" && (variant & 4u);
    constexpr uint32_t stack = eq::sys::STCKST;
    constexpr uint32_t marker = 0x87654321;
    sound_bench::Output audio[2];
    for (auto *m : {&original, &port}) {
        const bool cpp = m == &port;
        if (!m->load_state("ladder.state")) return false;
        auto sym = [&](const char *name) { return m->symbol(name); };
        auto &c = m->cpu;
        game_ram_bytes = m->ram.data();
        gsp_native_clear();
        if ((cpp || fault) && !native::register_all(sym, error)) return false;
        if (test == ReversalCase::pool_fault &&
            !gsp_native_register(sym("ERRORLOG"), 1, stop_on_diagnostic, "bench error handler")) return false;
        c.trace = nullptr;
        c.stop = 0;
        c.fault = nullptr;
        c.fault_pc = 0;
        gsp_set_st(&c, (variant * 0x10000000u) | (narrow ? 0xc30u : 0x30u));
        for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = marker + reg;
        c.r[SP] = stack;
        wr_long(&c, stack - 32, marker);
        wr_long(&c, stack - 64, marker);
        const auto wrestler = sym("SPRCSTR") + side * eq::mproc::SPRCSIZ;
        process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
        wr_long(&c, sym("ACTIVE"), wrestler);
        wr_long(&c, wrestler, 0);
        c.r[A13] = wrestler;
        c.r[A12] = wrestler + eq::mproc::SPRCSIZ - 32;
        const auto number = test == ReversalCase::invalid_fighter ? 7u : variant & 4u ? 8u : 3u;
        wr_word(&c, wrestler + P::WRESTLERNUM, number);
        wr_word(&c, wrestler + P::PLYRNUM, effect == "award" && sound_active ? 4 : side);
        wr_word(&c, wrestler + P::PLYR_SIDE, side);
        const auto victim = sym("SPRCSTR") + (1u - side) * eq::mproc::SPRCSIZ;
        wr_long(&c, wrestler + P::WHOIHIT, victim);
        wr_word(&c, victim + P::WRESTLERNUM, sound_active ? 3 : 0);
        wr_word(&c, victim + P::PLYRNUM, 1u - side);
        c.r[A2] = victim;
        audio[cpp].attach(*m);
        sound_bench::prepare(*m);
        wr_word(&c, sym("ENDLESS_SOUND"), sound_active);
        wr_long(&c, sym("RAND"), 0x74398ca7u ^ (variant * 0x43216987u));
        if (test == ReversalCase::pool_fault) wr_long(&c, sym("FREE"), 0);
        bool ok;
        if (cpp) {
            if (effect == "award") ok = award_round_for_move(&c, operand);
            else if (effect == "reversal") ok = announce_move_reversal(&c);
            else if (effect == "puppet") {
                set_result_flags(&c, c.r[A14] = rd_long(&c, wrestler + P::WHOIHIT));
                ok = attach_move_puppet(&c);
            } else if (effect == "animation") ok = restart_move_hit_animation(&c, operand);
            else {
                set_result_flags(&c, c.r[A1] = rd_word(&c, victim + P::PLYRNUM));
                check_move_link_health(&c);
                ok = !c.stop;
            }
        } else if (fault)
            ok = reversal_with_guest_save(&c);
        else {
            ok = gsp_run_until(&c, begin, end) != 0 && c.pc == end;
            if (ok && effect == "reversal") c.r[A8] = restore_register(&c);
            else if (ok && effect == "award") {
                c.r[A10] = restore_register(&c);
                c.r[A0] = restore_register(&c);
            } else if (ok && effect == "health") {
                c.r[A13] = gsp_pop(&c);
                c.r[A10] = gsp_pop(&c);
            } else if (ok) c.r[A13] = restore_register(&c);
        }
        if (ok == fault || (fault ? !c.stop : c.r[SP] != stack)) {
            std::fprintf(stderr, "%s stopped at %08X SP=%08X (%s)\n", cpp ? "C++" : "reference",
                         c.pc, c.r[SP], c.fault ? c.fault : "unexpected return");
            return false;
        }
        if (cpp && !fault) {
            const bool pair = effect == "health" || (effect == "award" && !narrow);
            if (rd_long(&c, stack - 32) != marker || (pair && rd_long(&c, stack - 64) != marker))
                return false;
        }
        if (fault && rd_long(&c, stack - 32) != marker + A8) return false;
    }
    if (fault && (original.cpu.fault_pc != port.cpu.fault_pc || original.cpu.pc != port.cpu.pc)) return false;
    return audio[0].writes == audio[1].writes && machine_comparison::same(original, port);
}
}

int check_saved_move_calls(int argc, char **argv)
{
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    unsigned cases = 0;
    if (argc == 0 || argc % 4) return 2;
    for (int i = 0; i < argc; i += 4) {
        const std::string_view kind = argv[i];
        if (kind != "award" && kind != "reversal" && kind != "puppet" && kind != "animation" && kind != "health")
            return 2;
        const uint32_t begin = std::strtoul(argv[i + 1], nullptr, 16);
        const uint32_t end = std::strtoul(argv[i + 2], nullptr, 16);
        const uint32_t operand = std::strtoul(argv[i + 3], nullptr, 16);
        for (unsigned variant = 0; variant < 8; ++variant) {
            if (!compare_effect(original, port, error, kind, begin, end, operand, variant, ReversalCase::normal)) {
                std::fprintf(stderr, "move save region %08X-%08X variant %u: %s\n", begin, end, variant, error.c_str());
                return 1;
            }
            ++cases;
        }
    }
    for (auto route : {ReversalCase::invalid_fighter, ReversalCase::pool_fault}) {
        if (!compare_effect(original, port, error, "reversal", 0, 0, 0, 2, route)) {
            std::fprintf(stderr, "reversal failure %u: %s\n", unsigned(route), error.c_str());
            return 1;
        }
        ++cases;
    }
    std::printf("%u saved-call cases match flags, registers, live RAM, sound depth and failure state\n", cases);
    return cases > 2 ? 0 : 2;
}

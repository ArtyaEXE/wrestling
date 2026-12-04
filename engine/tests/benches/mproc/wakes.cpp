#include "game/mproc.h"
#include "game/switch_input.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::mproc;
uint32_t wake, sleep_call, sleep_loop, end_tick;
std::vector<uint32_t> order;
std::vector<SwitchEdge> input_edges;
unsigned direct_input_wakes;

int task(gsp_t *c)
{
    order.push_back(c->r[A8]);
    if (c->r[A8] == 1) return sleep(c, sleep_call, 1, wake);
    return sleep(c, LoopSleep{sleep_loop}, 2, wake);
}

int input_task(gsp_t *c)
{
    const auto saved_fighter = c->r[A8];
    if (c->running_slice == GSP_DIRECT_TASK) {
        ++direct_input_wakes;
        c->r[A8] = 0;
        c->r[A11] = 999;
    }
    input_edges.push_back(read_switch_edge(c, resume_input_window(c), eq::game::J_TOWARD, 0));
    c->r[A8] = saved_fighter;
    return sleep(c, sleep_call, 1, wake);
}
}

int check_wakes()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    const auto sym = [&](const char *s) { return m.symbol(s); };
    const auto dispatch = sym("prcd1"), head = sym("ACTIVE"), first = sym("PRCSTR");
    wake = sym("match_timer");
    end_tick = sym("update_timer");
    sleep_call = sym("PRCSLP");
    sleep_loop = sym("PRCLSP");
    const auto initial = m.cpu;
    auto &c = m.cpu;
    auto reset = [&] {
        c = initial;
        c.trace = nullptr;
        std::fill(m.ram.begin(), m.ram.end(), 0);
        gsp_set_st(&c, 0x30);
        c.r[SP] = eq::sys::STCKST;
        wr_long(&c, head, first);
        for (unsigned i = 0; i < 2; ++i) {
            const auto slot = first + i * P::PRCSIZ;
            wr_long(&c, slot, i ? 0 : slot + P::PRCSIZ);
            wr_long(&c, slot + P::PWAKE, wake);
            wr_long(&c, slot + P::PWAKE - 32, i + 1);
            wr_word(&c, slot + P::PTIME, 1);
        }
        order.clear();
    };
    gsp_native_clear();
    if (!register_process_lifecycle(sym, error) || !gsp_native_register_entry(wake, task, "test task") ||
        !gsp_native_register_entry(end_tick, [](gsp_t *cpu) { cpu->budget = 0; return 1; }, "end test tick")) return 2;

    // A normal slice can consume both kinds of sleep directly. A dispatch observer sees each entry.
    std::vector<uint8_t> reference_ram;
    for (bool tracing : {true, false}) {
        reset();
        unsigned visits = 0;
        if (tracing) {
            c.trace_user = &visits;
            c.trace = [](gsp_t *cpu, void *n) { if (cpu->pc == wake) ++*static_cast<unsigned *>(n); };
        }
        for (int tick = 0; tick < 3; ++tick) {
            c.r[A13] = head;
            gsp_push(&c, end_tick);
            c.pc = dispatch;
            gsp_run(&c, 1000);
            if (c.stop || c.pc != end_tick || c.r[SP] != eq::sys::STCKST || c.running_slice) return 1;
        }
        if (order != std::vector<uint32_t>{1, 2, 1, 1, 2} || visits != (tracing ? 5u : 0u)) return 1;
        if (tracing) reference_ram = m.ram;
        else if (reference_ram != m.ram) return 1;
    }
    reset();
    c.r[A13] = head;
    if (!gsp_run_until(&c, dispatch, wake) || !order.empty() || c.pc != wake) return 1;
    // Every native task exit has the original machine representation when an IRQ wins the boundary.
    const auto die_entry = sym("SUCIDE");
    for (TaskExit kind : {TaskExit::sleep, TaskExit::loop_sleep, TaskExit::end}) {
        for (bool interrupt : {false, true}) {
            reset();
            const auto stack = c.r[SP], next_wake = wake + 16;
            if (!next_wake || gsp_native_find_entry(next_wake)) return 2;
            wr_long(&c, first + P::PRCSIZ + P::PWAKE, next_wake);
            m.process_frame.phase = ProcessFrame::dispatching;
            m.process_frame.return_slot = stack;
            c.pc = wake;
            c.r[A13] = first;
            c.running_slice = GSP_DIRECT_TASK;
            c.budget = 1000;
            constexpr uint32_t marker = 0x12345678;
            wr_long(&c, stack - 32, marker);
            c.r[A7] = marker;
            c.r[A3] = c.r[A4] = marker;
            switch (kind) {
            case TaskExit::sleep: sleep(&c, sleep_call, 3, wake); break;
            case TaskExit::loop_sleep: sleep(&c, LoopSleep{sleep_loop}, 3, wake); break;
            case TaskExit::end: die(&c, die_entry); break;
            }
            const WalkCarryover carried = kind == TaskExit::sleep ? WalkCarryover{0, {}} :
                kind == TaskExit::loop_sleep ? WalkCarryover{{}, eq::game::MOVE_DOWN} :
                WalkCarryover{eq::game::MOVE_UP, eq::game::MOVE_DOWN};
            finish_task_walk_carryover(&c, 1, carried);
            if (!m.process_frame.yielded || m.process_frame.yielded->kind != kind || c.r[A7] != marker ||
                c.r[SP] != stack || c.pc != wake || rd_long(&c, stack - 32) != marker ||
                c.r[A3] != marker || c.r[A4] != marker) return 1;
            if (interrupt) {
                c.st_rest |= GSP_ST_IE;
                c.io[0x11] = c.io[0x12] = GSP_INT_DI;
            }
            c.running_slice = GSP_FRAME_SLICE;
            continue_after_task_yield(&c);
            if (m.process_frame.yielded || c.r[A3] != carried.movement.value_or(marker) ||
                c.r[A4] != carried.facing.value_or(marker)) return 1;
            if (interrupt) {
                const auto target = kind == TaskExit::end ? die_entry : kind == TaskExit::sleep ? sleep_call : sleep_loop;
                if (c.pc != target || c.r[SP] != (kind == TaskExit::sleep ? stack - 32 : stack) ||
                    rd_long(&c, stack - 32) != (kind == TaskExit::sleep ? wake : marker) ||
                    c.r[A7] != (kind == TaskExit::loop_sleep ? wake : marker)) return 1;
            } else {
                if (c.pc != next_wake || c.r[SP] != stack || rd_long(&c, stack - 32) != marker) return 1;
                if (kind == TaskExit::end) {
                    if (rd_long(&c, head) != first + P::PRCSIZ) return 1;
                } else if (rd_word(&c, first + P::PTIME) != 3 || rd_long(&c, first + P::PWAKE) != wake) return 1;
            }
            m.process_frame = {};
        }
    }
    reset();
    c.r[A3] = c.r[A4] = 0x12345678;
    finish_task_walk_carryover(&c, 1, {{}, eq::game::MOVE_DOWN});
    if (m.process_frame.yielded || c.r[A3] != 0x12345678 || c.r[A4] != eq::game::MOVE_DOWN) return 1;
    // An IRQ pending at the actual transfer must run before the selected task.
    reset();
    c.running_slice = GSP_FRAME_SLICE;
    c.r[A13] = head;
    c.budget = 1000;
    c.st_rest |= GSP_ST_IE;
    c.io[0x11] = c.io[0x12] = GSP_INT_DI;
    dispatch_next(&c);
    if (c.pc != wake || !order.empty()) return 1;

    const auto input_wake = sym("hrt_hdhold_combo1");
    if (!input_wake || !gsp_native_register_entry(input_wake, input_task, "test input window")) return 2;
    wake = input_wake;
    const char *snapshot = "bench_mproc_input_window.state";
    unsigned input_comparisons = 0;
    for (bool pending : {false, true}) {
        reset();
        const auto fighter = sym("SPRCSTR");
        for (unsigned i = 0; i < 2; ++i) {
            const auto actor = fighter + i * P::SPRCSIZ;
            const auto slot = first + i * P::PRCSIZ;
            wr_long(&c, slot + P::PA8, actor);
            wr_long(&c, slot + P::PA11, i ? 1 : 2);
            wr_word(&c, actor + eq::plyr::STICK_REL_NEW, eq::game::J_TOWARD);
            if (pending) wr_long(&c, actor + eq::plyr::SPECIAL_MOVE_ADDR, wake);
        }
        if (!m.save_state(snapshot)) return 2;
        for (bool tracing : {true, false}) {
            reset();
            if (!m.load_state(snapshot)) return 2;
            if (tracing) c.trace = [](gsp_t *, void *) {};
            input_edges.clear();
            direct_input_wakes = 0;
            c.r[A13] = head;
            gsp_push(&c, end_tick);
            c.pc = dispatch;
            gsp_run(&c, 1000);
            if (c.stop || c.pc != end_tick || c.r[SP] != eq::sys::STCKST || direct_input_wakes != (tracing ? 0u : 2u) ||
                input_edges != std::vector<SwitchEdge>{pending ? SwitchEdge::pending : SwitchEdge::matched,
                                                       SwitchEdge::expired} ||
                rd_long(&c, first + P::PA11) != 1 || rd_long(&c, first + P::PRCSIZ + P::PA11) != 0) {
                std::fprintf(stderr, "restored input window mismatch (tracing=%d pending=%d)\n", tracing, pending);
                return 1;
            }
            if (tracing) reference_ram = m.ram;
            else if (reference_ram != m.ram) return 1;
            input_comparisons += 2;
        }
        std::remove(snapshot);
    }
    std::printf("%u restored input wakes matched around the deadline, with separate fighter contexts\n", input_comparisons);
    std::puts("Seven walk operand handoffs matched for direct, interrupted and external task completion");
    std::puts("Process order and both sleep forms matched for three ticks; trace, IRQ and synchronous stop retained");
    return 0;
}

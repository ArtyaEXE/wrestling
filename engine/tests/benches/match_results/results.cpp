#include "../machine_compare.h"
#include "../screen_process.h"

namespace
{
using namespace wwf;
using namespace game;
int streaks(unsigned &cases)
{
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    for (unsigned status : {1, 2, 3})
        for (unsigned winner : {0, 1, 2, 3})
            for (int streak : {-2, 0, 1, 2, 5, 10, 0x7fff}) {
                for (auto *m : {&original, &port}) {
                    gsp_native_clear();
                    if (!m->load_state("ladder.state")) return 2;
                    game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *name) { return m->symbol(name); };
                    auto *c = &m->cpu;
                    gsp_set_st(c, 0x30);
                    c->r[SP] = eq::sys::STCKST;
                    c->r[A13] = sym("SPRCSTR");
                    c->r[A12] = c->r[A13] + eq::mproc::SPRCSIZ - 32;
                    wr_word(c, sym("PSTATUS"), status);
                    wr_word(c, sym("match_winner"), winner);
                    wr_word(c, sym("p1winstreakd"), streak);
                    wr_word(c, sym("p2winstreakd"), streak - 1);
                    wr_word(c, sym("p1winstreak"), streak);
                    wr_word(c, sym("p2winstreak"), streak + 2);
                    if (m == &port && !native::register_all(sym, error)) return 2;
                    if (!call(c, sym("increment_wincount"))) return 1;
                }
                if (!machine_comparison::same(original, port) || original.cmos != port.cmos) {
                    std::fprintf(stderr, "streak status %u winner %u previous %d ST %08x/%08x\n", status, winner,
                                 streak, gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
                    return 1;
                }
                ++cases;
            }
    return 0;
}
} // namespace

int check_results()
{
    unsigned cases = 0;
    if (int rc = streaks(cases)) return rc;
    using screen_bench::Process;
    namespace P = wwf::eq::plyr;
    namespace M = wwf::eq::mproc;
    constexpr unsigned damage_cases = 6;
    constexpr unsigned min_display = eq::display::TSEC;
    struct Snapshot {
        std::string path;
        unsigned tick;
        uint32_t parent;
    };
    std::vector<Snapshot> snapshots;
    auto input_at = [min_display](unsigned variant, unsigned tick) {
        ArcadeInput input{};
        if ((variant & 1) && tick == min_display + 4) input.player[1] = BTN_PUNCH;
        return input;
    };
    std::vector<std::vector<Process::Tick>> refs;
    for (bool cpp : {false, true}) {
        Process run;
        if (!run.init(cpp)) return 2;
        for (unsigned i = 0; i < 14; ++i) {
            const bool challenger = i >= damage_cases;
            const char *entry = challenger ? "game_interrupt" : "show_most_damage";
            if (!run.restore(entry)) return 2;
            auto sym = [&](const char *name) { return run.sym(name); };
            if (challenger) {
                if (!run.core.load_state("match_loop.state")) return 2;
                run.parent = run.core.peek32(sym("ACTIVE"));
                while (run.parent && run.word(run.parent + M::PROCID) != eq::game::GAME_PID)
                    run.parent = run.core.peek32(run.parent);
                if (!run.parent) return 2;
                run.core.poke32(run.parent + M::PWAKE, sym(entry));
                run.word(run.parent + M::PTIME, 1);
            }
            run.word(sym("PSTATUS"), 3);
            run.word(sym("match_winner"), (i / 2) % 4);
            const auto roster = sym("process_ptrs"), first = sym("SPRCSTR");
            if (!challenger) {
                run.core.poke32(roster, first);
                run.core.poke32(roster + 32, first + M::SPRCSIZ);
                run.core.poke32(roster + 64, first + 2 * M::SPRCSIZ);
                run.core.poke32(roster + 96, 0);
                for (unsigned j = 0; j < 3; ++j) {
                    auto p = first + j * M::SPRCSIZ;
                    run.word(p + P::PLYRNUM, j);
                    run.word(p + P::PLYR_TYPE, j == 2 ? P::PTYPE_DRONE : P::PTYPE_PLAYER);
                    run.word(p + P::DAMAGE_GIVEN, j == 2 ? 500 : (i % 3 == 0 ? 0 : (j == i % 2 ? 100 : 31)));
                }
            }
            if (challenger && (i & 1)) run.core.poke32(roster, 0);
            if (i == 5) run.core.poke32(roster + 32, 0);
            auto hook = gsp_native_find(sym(entry));
            const auto before = hook ? hook->calls : 0;
            std::vector<Process::Tick> trace;
            const unsigned ticks = challenger ? 125 : 3 * min_display + 2;
            const unsigned snapshot_tick = i & 1 ? min_display + 2 : min_display / 2;
            for (unsigned tick = 0; tick < ticks; ++tick) {
                if (!cpp && !challenger && tick == snapshot_tick) {
                    const auto wake = sym(i & 1 ? "WRESTLE::__blk347.wait_lp.wake" : "WRESTLE::__blk347.p1_most.wake");
                    if (run.core.peek32(run.parent + M::PWAKE) != wake) return 1;
                    const auto path = "damage-wait-" + std::to_string(i) + ".state";
                    if (!run.core.save_state(path)) return 2;
                    snapshots.push_back({path, tick, run.parent});
                }
                if (!run.step(input_at(i, tick), trace)) return 1;
            }
            if (!cpp)
                refs.push_back(std::move(trace));
            else if (!hook || hook->calls == before || refs[i] != trace) {
                auto diff = std::mismatch(refs[i].begin(), refs[i].end(), trace.begin());
                std::fprintf(stderr, "%s variant %u first difference at frame %zu\n", entry, i,
                             size_t(diff.first - refs[i].begin()) + 1);
                return 1;
            } else
                ++cases;
        }
    }

    std::vector<std::vector<Process::Tick>> restored_refs;
    for (bool cpp : {false, true}) {
        Process resumed;
        if (!resumed.init(cpp, true)) return 2;
        for (unsigned i = 0; i < snapshots.size(); ++i) {
            const auto &snapshot = snapshots[i];
            if (!resumed.core.load_state(snapshot.path)) return 2;
            resumed.parent = snapshot.parent;
            std::vector<Process::Tick> trace;
            for (unsigned tick = snapshot.tick; tick < refs[i].size(); ++tick)
                if (!resumed.step(input_at(i, tick), trace)) return 1;
            if (!cpp) {
                restored_refs.push_back(std::move(trace));
            } else {
                if (resumed.core.used_virtual_cpu()) {
                    std::fprintf(stderr, "restored damage summary variant %u used the virtual CPU\n", i);
                    return 1;
                }
                const auto diff = std::mismatch(restored_refs[i].begin(), restored_refs[i].end(), trace.begin());
                if (diff.first != restored_refs[i].end()) {
                    std::fprintf(stderr, "restored damage summary variant %u first differs at frame %zu\n",
                                 i, snapshot.tick + size_t(diff.first - restored_refs[i].begin()) + 1);
                    return 1;
                }
                std::remove(snapshot.path.c_str());
            }
        }
    }
    std::printf("%u win-streak, damage summary and challenger comparisons\n", cases);
    std::printf("%zu original damage waits restored through button press or timeout\n", snapshots.size());
    return 0;
}

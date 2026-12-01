#include "../process_pool.h"
#include "machine/machine.h"
#include <algorithm>
#include <cstdio>

namespace {
bool check_opponent(unsigned opponent_id, unsigned combo, bool swapped, bool native_enabled)
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace M = eq::mproc;
    machine::Machine machine;
    std::string error;
    if (!machine.init("../../xlat", error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return false;
    }
    auto sym = [&](const char *name) { return machine.symbol(name); };
    gsp_native_clear();
    if (native_enabled && !native::register_all(sym, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return false;
    }
    auto &c = machine.cpu;
    const auto fighter = sym("SPRCSTR") + swapped * M::SPRCSIZ;
    const auto victim = sym("SPRCSTR") + !swapped * M::SPRCSIZ;
    const auto script = sym("yok_combo_spinslam_anim"), start = sym("_next_command1");
    const auto callback = sym("__blk1002#set_immob"), child_entry = sym("__blk1002#keep_ongrnd");
    if (!script || !start || !callback || !child_entry) return false;
    const auto wake = sym("YOKSEQ3::__blk1002.keep_ongrnd.wake");
    if (!wake) return false;
    struct Visits {
        std::array<uint32_t, 3> addresses;
        std::array<unsigned, 3> counts{};
    } visits{{callback, child_entry, wake}};
    gsp_block_profile profile{nullptr, 0, &visits, [](void *data, uint32_t pc) {
        auto &v = *static_cast<Visits *>(data);
        for (size_t i = 0; i < v.addresses.size(); ++i)
            if (v.addresses[i] == pc) ++v.counts[i];
    }, nullptr};
    c.block_profile = &profile;
    gsp_set_st(&c, 0x30);
    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
    wr_long(&c, sym("ACTIVE"), fighter);
    wr_long(&c, fighter, 0);
    c.r[SP] = eq::sys::STCKST;
    c.r[A13] = fighter;
    c.r[A10] = fighter + P::ANIMODE;
    c.r[A4] = script;
    wr_word(&c, fighter + P::WRESTLERNUM, eq::sound_h::W_YOKO);
    wr_word(&c, fighter + P::COMBO_COUNT, combo);
    wr_word(&c, victim + P::WRESTLERNUM, opponent_id);
    wr_word(&c, victim + P::IMMOBILIZE_TIME, 17);
    wr_word(&c, fighter + P::CLOSEST_NUM, !swapped);
    wr_long(&c, sym("process_ptrs") + 32 * !swapped, victim);
    wr_long(&c, sym("process_ptrs") + 32 * swapped, fighter);
    wr_long(&c, fighter + P::WHOIHIT, victim);
    wr_long(&c, victim + P::WHOHITME, fighter);
    wr_word(&c, sym("combo_audit_done"), 1);
    // Suppress the independent post-combo message while running the ROM animation.
    wr_long(&c, fighter + P::STATUS_FLAGS, 1u << P::B_COMBO_BROKEN);
    if (!call(&c, start)) {
        std::fprintf(stderr, "animation stopped at %08x: %s\n", c.fault_pc, c.fault);
        return false;
    }
    const auto *handler = gsp_native_find(start);
    if (native_enabled && (!handler || !handler->calls)) return false;
    const bool special = opponent_id == eq::sound_h::W_DOINK || opponent_id == eq::sound_h::W_RAZOR;
    const auto children = process_bench::children(&c, fighter);
    const auto immob = std::count_if(children.begin(), children.end(), [&](const auto &child) {
        return child[1] == child_entry && child[3] == victim;
    });
    if (immob != int(special)) {
        std::fprintf(stderr, "%zu children, %d immobilizers\n", children.size(), int(immob));
        return false;
    }
    if (special) {
        // The first dispatch starts the child. Ten subsequent ticks expire its sleep.
        for (unsigned tick = 0; tick <= 10; ++tick) {
            c.r[A13] = fighter;
            if (!call(&c, sym("prcd1"))) {
                std::fprintf(stderr, "scheduler stopped on tick %u at %08x: %s\n", tick, c.fault_pc, c.fault);
                return false;
            }
            const auto timer = rd_word(&c, victim + P::IMMOBILIZE_TIME);
            const unsigned before_wake = combo ? 0 : 80;
            if (timer != (tick == 10 ? 60u : before_wake)) {
                std::fprintf(stderr, "tick %u: immobilize timer %u\n", tick, timer);
                return false;
            }
        }
    }
    if (!special && rd_word(&c, victim + P::IMMOBILIZE_TIME) != 17) return false;
    std::printf("opponent %u, combo %u, side %u, native %u, translated blocks %u/%u/%u, immobilize %u\n",
                opponent_id, combo, unsigned(swapped), unsigned(native_enabled), visits.counts[0], visits.counts[1],
                visits.counts[2], rd_word(&c, victim + P::IMMOBILIZE_TIME));
    return std::all_of(visits.counts.begin(), visits.counts.end(),
                       [&](unsigned count) { return count == unsigned(special && !native_enabled); });
}
} // namespace

int check_spinslam()
{
    for (const auto id : {wwf::eq::sound_h::W_DOINK, wwf::eq::sound_h::W_RAZOR, wwf::eq::sound_h::W_BRET}) {
        for (unsigned combo : {0u, 3u}) {
            for (bool cpp : {false, true}) {
                if (!check_opponent(id, combo, false, cpp) || !check_opponent(id, combo, true, cpp)) {
                    std::fprintf(stderr, "spin slam failed for opponent %u, combo %u, native %u\n", id, combo, unsigned(cpp));
                    return 1;
                }
            }
        }
    }
    return 0;
}

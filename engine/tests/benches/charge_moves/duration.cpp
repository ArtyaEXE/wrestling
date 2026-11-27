#include "../screen_process.h"
#include "cpu/gsp.h"

int check_duration()
{
    using namespace screen_bench;
    namespace W = eq::plyr;
    struct Move { const char *entry, *script; unsigned bit; };
    const Move moves[] = {
        {"bam_charge_neckbreaker", "bam_neckbreaker2_anim", 2},
        {"hrt_charge_flying_kick", "hrt_flying_kick_anim", 4},
        {"hrt_charge_face_rake", "hrt_rake_face_anim", 0},
        {"dnk_charge_flykick", "dnk_flying_kick_anim", 4},
        {"rzr_charge_slashes", "rzr_repeat_slash_anim", 0},
        {"shn_charge_suplex", "shn_gsuplex_anim", 0}
    };
    for (const auto &move : moves) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore(move.entry)) return 2;
            const auto fighter = run.sym("SPRCSTR") + 4*P::SPRCSIZ;
            const auto opponent = fighter + P::SPRCSIZ;
            run.core.poke32(run.parent + P::PA8, fighter);
            run.core.poke32(run.sym("process_ptrs") + 3*32, opponent);
            run.word(fighter + W::CLOSEST_NUM, 3); run.word(fighter + W::GETUP_TIME, 0);
            run.word(fighter + W::PLYRMODE, W::MODE_NORMAL); run.word(opponent + W::PLYRMODE, W::MODE_NORMAL);
            run.word(fighter + W::ANIMODE, 0); run.word(fighter + W::MOVE_DIR, 0);
            run.word(fighter + W::NEW_FACING_DIR, 6);
            run.core.poke32(fighter + W::SPECIAL_MOVE_ADDR, 0);
            const bool neckbreaker = move.bit == 2;
            const unsigned length = neckbreaker ? 365 : 205;
            std::vector<Process::Tick> trace;
            for (unsigned f = 0; f < length; ++f) {
                run.word(fighter + W::BUT_VAL_CUR, f == 99 || f == 199 ? 0 : 1u << move.bit);
                if (!run.step({}, trace)) return cpp ? 1 : 2;
                const auto script = run.core.peek32(fighter + W::SPECIAL_MOVE_ADDR);
                if ((cpp && trace.back() != expected[f]) ||
                    script != (f < 199 ? 0 : run.sym(move.script)) ||
                    (f == 99 && run.word(run.parent + W::SM_USRW1) != 0) ||
                    (neckbreaker && f == 199 && trace.back()[2] != 3 * eq::display::TSEC)) {
                    std::fprintf(stderr,"charge %s scheduler frame %u script %08x count %u time %llu\n",
                        move.entry,f,script,run.word(run.parent + W::SM_USRW1),
                        static_cast<unsigned long long>(trace.back()[2])); return cpp ? 1 : 2;
                }
            }
            if (cpp && !gsp_native_find(run.sym(move.entry))->calls) return 2;
            if (!cpp) expected = std::move(trace);
        }
    }
    std::puts("Six charge processes matched at 99 and 100 ticks, including neckbreaker recovery");
    return 0;
}

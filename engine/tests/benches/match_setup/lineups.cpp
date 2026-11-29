#include "../screen_process.h"
#include "cpu/gsp.h"
#include <algorithm>

int check_lineups()
{
    using namespace screen_bench;
    struct Lineup { unsigned humans, opponents, matches; bool team, rumble, final; };
    const Lineup cases[] = {
        {0,1,0,false,false,false}, {1,1,0,false,false,false}, {2,2,1,false,false,false},
        {1,3,2,false,false,false}, {2,1,0,false,false,true}, {1,3,0,false,false,true},
        {3,1,0,false,false,false}, {3,1,2,false,false,false}, {3,1,0,true,false,false},
        {3,2,1,false,true,false}, {3,2,2,false,true,true}
    };
    std::vector<std::vector<Process::Tick>> references;
    for (bool cpp : {false,true}) {
        Process run;
        if (!run.init(cpp)) return 2;
        for (unsigned i = 0; i < std::size(cases); ++i) {
            const auto test = cases[i];
            if (!run.restore("start_match")) return 2;
            auto sym = [&](const char *name){return run.sym(name);};
            run.word(sym("PSTATUS"),test.humans);
            run.word(sym("NUM_OPPS"),test.opponents);
            run.word(sym("total_matches"),test.matches);
            run.word(sym("royal_rumble"),test.rumble);
            run.word(sym("belt_type"),test.final);
            run.word(sym("WHAT_SPEED"),10);
            run.word(sym("WHAT_DELAY"),20);
            run.word(sym("index1"),1);
            run.word(sym("index2"),3);
            auto row = sym("LADDER") + (test.final ? eq::progress_asm::FINAL_BATTLE-1 : 1)*32;
            run.core.poke32(sym("CURRENT_LADDER"),row);
            run.core.poke32(row,0x02060704);
            for (auto request : {"p1powerup_request","p2powerup_request"})
                run.core.poke32(sym(request),test.team ? eq::game::BUDDY_MODE : 0);
            run.word(sym("p1pins"),11);
            run.word(sym("p2pins"),12);
            run.word(sym("finish_completed"),1);
            run.word(sym("match_over"),1);
            run.word(sym("any_hits"),1);
            run.core.poke32(sym("COMBO_FLASH_FLAG"),0x12345678);
            std::vector<Process::Tick> trace;
            auto hook = gsp_native_find(sym("start_match"));
            const auto before = hook ? hook->calls : 0;
            bool reached_match = false;
            for (unsigned frame = 0; frame < 45; ++frame) {
                if (!run.step({},trace)) return 1;
                if (run.core.peek32(run.parent+P::PWAKE) == sym("WRESTLE::__blk363.no_bg.wake")) {
                    reached_match = true;
                    break;
                }
            }
            if (!reached_match) {
                std::fprintf(stderr,"lineup %u did not reach the first match tick (%s)\n",i,cpp ? "C++" : "original");
                return 1;
            }
            if (!cpp) references.push_back(std::move(trace));
            else {
                const auto &ref = references[i];
                const auto diff = std::mismatch(ref.begin(),ref.end(),trace.begin(),trace.end());
                if (!hook || hook->calls == before || diff.first != ref.end() || diff.second != trace.end()) {
                    std::fprintf(stderr,"lineup %u first difference at frame %zu\n",i,size_t(diff.first-ref.begin())+1);
                    if (diff.first != ref.end() && diff.second != trace.end())
                        for (unsigned field=0; field<diff.first->size(); ++field)
                            if ((*diff.first)[field] != (*diff.second)[field]) std::fprintf(stderr,"field %u %llx/%llx\n",field,
                                (unsigned long long)(*diff.first)[field],(unsigned long long)(*diff.second)[field]);
                    return 1;
                }
            }
        }
    }
    std::printf("%zu match lineups compared from setup through the first match tick\n",std::size(cases));
    return 0;
}

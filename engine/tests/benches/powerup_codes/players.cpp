#include "../screen_process.h"

int check_players()
{
    using namespace screen_bench;
    namespace G=eq::game;
    unsigned successes=0;
    for (unsigned mode=0;mode<16;++mode) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("powerup_check")) return 2;
            const auto left=run.sym("p1powerup_request"), right=run.sym("p2powerup_request");
            run.core.poke32(left,0x200); run.core.poke32(right,0x400);
            run.word(run.sym("royal_rumble"),mode&1); run.word(run.sym("do_show_options"),!(mode&2));
            run.word(run.sym("PSTATUS"),mode&4 ? 3 : 1); run.word(run.sym("NUM_OPPS"),mode&8 ? 2 : 1);
            const char *flags[]={"blocking_off","ring_out_on","move_names_on","drone_meters_on","instant_combos_on","hyper_speed_on","no_ring_on"};
            for (const auto field : flags) run.word(run.sym(field),1);
            std::vector<Process::Tick> trace;
            for (unsigned frame=0;frame<32;++frame) {
                ArcadeInput input{};
                if (frame>=6 && frame<26 && frame%4==2) input.player[0]=BTN_BLOCK;
                if (frame>=6 && frame<22 && frame%4==2) input.player[1]=BTN_PUNCH;
                if (!run.step(input,trace)) return cpp ? 1 : 2;
            }
            const auto p1=run.core.peek32(left),p2=run.core.peek32(right);
            const auto meters=mode&12 ? 0u : G::D_METERS_ON;
            if (p1!=(mode&2 ? 0x200u : meters|(mode&1 ? 0u : G::BLOCKING_OFF|G::BUDDY_MODE)) ||
                p2!=(mode&2 ? 0x400u : meters|G::MOVE_NAMES_ON)) {
                std::fprintf(stderr,"powerup players mode %u requests %x/%x\n",mode,p1,p2); return cpp ? 1 : 2;
            }
            if (!cpp) expected=trace;
            else if (trace!=expected) return 1;
        }
        ++successes;
    }
    std::printf("%u two-player powerup sessions matched through child creation, input and requests\n",successes);
    return 0;
}

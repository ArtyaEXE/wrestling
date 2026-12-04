#include "../match_screen.h"

int check_paths()
{
    return match_bench::compare_screens({{"do_fireworks", 1, 0, 600, false, false, false, nullptr, 0, false, 1500, 2100,
                                          {"FIREWORK::__blk185.do_exfw_loop.wake", "FIREWORK::__blk185.cheer_lp.wake"}},
                                         {"show_wrestler_end_story", 1, 0, 1300, false, true, true, nullptr, 0, false, 1500, 2100,
                                          {"STORIES::.w_loop.wake", "STORIES::.but_wait.wake"}},
                                         {"show_wrestler_end_story", 2, 8, 1350, false, true, false, nullptr}});
}

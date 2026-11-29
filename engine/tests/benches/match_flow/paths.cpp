#include "../match_screen.h"

int check_paths()
{
    return match_bench::compare_screens({{"game_loop", 1, 0, 760, false, false, true, nullptr},
                                         {"pregame_show", 3, 2, 430, false, false, true, nullptr},
                                         {"pregame_show", 3, 2, 110, true, true, true, nullptr},
                                         {"pregame_show", 2, 1, 580, false, true, true, nullptr},
                                         {"WRESTLE::__blk363.no_bg.wake", 1, 0, 220, false, false, true,
                                          "WRESTLE::__blk314#game.after_start_match", 1, false},
                                         {"WRESTLE::__blk363.no_bg.wake", 2, 1, 220, false, false, true,
                                          "WRESTLE::__blk314#game.after_start_match", 1, false},
                                         {"WRESTLE::__blk363.no_bg.wake", 3, 1, 600, true, true, true,
                                          "WRESTLE::__blk314#game.after_start_match", 0, false},
                                         {"WRESTLE::__blk363.no_bg.wake", 3, 1, 760, true, true, true,
                                          "WRESTLE::__blk314#game.after_start_match", 3, false},
                                         {"WRESTLE::__blk363.no_bg.wake", 1, 4, 750, false, true, true,
                                          "WRESTLE::__blk314#game.after_start_match", 1, true}});
}

#include "../match_screen.h"

int check_paths()
{
    return match_bench::compare_screens({{"do_fireworks", 1, 0, 600, false, false, false, nullptr},
                                         {"show_wrestler_end_story", 1, 0, 1300, false, true, true, nullptr},
                                         {"show_wrestler_end_story", 2, 8, 1350, false, true, false, nullptr}});
}

#include "../match_screen.h"

int check_paths()
{
    return match_bench::compare_screens({{"GAME_BEATEN", 1, 0, 530, false, false, true, nullptr, 0, false, 1500, 2100,
                                          {"SELECT::are_we_waiting4.wake", "SELECT::NO_PROBLEM2.wake"}},
                                         {"GAME_BEATEN", 2, 8, 530, false, true, true, nullptr},
                                         {"GAME_BEATEN", 3, 1, 590, true, true, true, nullptr, 0, false, 1500, 2100,
                                          {"SELECT::are_we_waiting5.wake"}},
        {"GAME_BEATEN",3,6,130,true,false,true,nullptr,0,false,-1,0},
        {"GAME_BEATEN",3,6,130,true,false,true,nullptr,0,false,-1,650}});
}

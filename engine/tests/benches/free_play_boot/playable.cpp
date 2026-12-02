#include "core.h"
#include "cpu/gsp.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_set>

int check_playable()
{
    using namespace wwf;
    Core core;
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    std::string error;
    if (!core.init(cfg, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
    core.enable_original_block_profile();
    int visible = -1, select = -1, fight = -1;
    for (int f = 0; f < 1700; ++f) {
        ArcadeInput input;
        if (f >= 300 && f < 305) input.player[0] = BTN_START;
        for (int at : {700, 1000, 1300}) if (f >= at && f < at + 5) input.player[0] = BTN_PUNCH;
        if (!core.step(input)) { std::fprintf(stderr, "%s\n", core.error().c_str()); return 1; }
        if (f == 0) {
            const auto *entry = gsp_native_find(core.symbol("display_init"));
            if (entry && entry->calls) {
                std::fprintf(stderr, "cold start dispatched display_init\n");
                return 1;
            }
        }
        if (visible < 0) {
            const auto *pixels = core.frame_argb();
            if (std::any_of(pixels + 1, pixels + kScreenW * kScreenH, [&](uint32_t px) { return px != pixels[0]; }))
                visible = f;
        }
        if (core.game_state() == 2 && select < 0) select = f;
        if (core.game_state() == 4 && fight < 0) fight = f;
    }
    if (!core.write_original_block_profile("free-play-boot.blocks")) return 2;
    std::ifstream file("free-play-boot.blocks");
    if (!file) return 2;
    std::unordered_set<uint32_t> ran;
    for (std::string line; std::getline(file, line);) {
        uint32_t addr;
        if (!(std::istringstream(line) >> std::hex >> addr)) return 2;
        ran.insert(addr);
    }
    if (!file.eof()) return 2;
    for (const char *name : {"init_prog", "POWERTST", "POWERCMOS", "WARMSET", "InitPIC", "init_all", "SecFuncCheck",
                             "CKDIAG", "CMOS_VAL", "FAC_SET", "CLR_AUD", "CRED_P", "SET_DIP_COINAGE",
                             "P_START", "P_CONT", "REMOVE_CREDITS", "set_up_line_tables", "setup_each_right_table",
                             "setup_each_left_table", "display_init", "process_init", "dip_init", "INIT_TAB"}) {
        if (!core.symbol(name) || ran.count(core.symbol(name))) {
            std::fprintf(stderr, "unexpected translated entry %s\n", name);
            return 1;
        }
    }
    std::printf("first visible frame %d, free selection %d, match %d\n", visible, select, fight);
    return visible >= 0 && visible < 300 && select >= 300 && fight > select ? 0 : 1;
}

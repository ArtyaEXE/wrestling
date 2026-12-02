#include "core.h"
#include <array>
#include <cstdio>

int check_startup_options()
{
    using namespace wwf;
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    constexpr std::array names{"NPLAYERS", "TWOPLAYERS", "COUNTER_MODE", "VALIDATOR"};
    for (unsigned mode = 0; mode < 16; ++mode) {
        cfg.dip_on = static_cast<uint16_t>((mode & 3) | ((mode >> 2) << 14));
        std::array<uint16_t, names.size()> expected{};
        uint64_t reference_frame = 0;
        for (bool native : {false, true}) {
            Core core;
            std::string error;
            cfg.natives = native;
            if (!core.init(cfg, error) || !core.step({})) {
                std::fprintf(stderr, "startup options %04x: %s\n", cfg.dip_on,
                             error.empty() ? core.error().c_str() : error.c_str());
                return 2;
            }
            for (size_t i = 0; i < names.size(); ++i) {
                const auto address = core.symbol(names[i]);
                if (!address) return 2;
                const auto value = static_cast<uint16_t>(core.peek32(address));
                if (!native) expected[i] = value;
                else if (value != expected[i]) {
                    std::fprintf(stderr, "startup options %04x %s: original %u, C++ %u\n",
                                 cfg.dip_on, names[i], expected[i], value);
                    return 1;
                }
            }
            if (!native) reference_frame = core.game_hash();
            else if (core.game_hash() != reference_frame) {
                std::fprintf(stderr, "startup options %04x: frame 0 differs\n", cfg.dip_on);
                return 1;
            }
        }
    }
    std::puts("four startup words and frame 0 matched for all 16 option combinations");
    return 0;
}

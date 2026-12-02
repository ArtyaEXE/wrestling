#include "core.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>

namespace {
// Exercise carry, wraparound, a damaged audit checksum and the sound reset's invalid-volume fallback.
int check_startup_settings()
{
    using namespace wwf;
    constexpr auto stride = eq::link::C_BYTE_SIZE;
    constexpr auto record = eq::sys::CMOS + eq::audit::AUD_UPTIME * 6 * stride;
    constexpr auto volume = eq::link::ADJUSTORG + eq::audit::ADJVOLUME * eq::link::ADJ_SIZE;
    for (uint32_t initial : {255u, UINT32_MAX}) {
        std::array<uint64_t, 10> expected{};
        for (bool native : {false, true}) {
            Core core;
            CoreConfig cfg;
            cfg.prog_dir = "../../xlat";
            cfg.gen_dir = "../../xlat/gen";
            cfg.img_dir = WWF_BENCH_IMAGES;
            cfg.natives = native;
            std::string error;
            if (!core.init(cfg, error) || !core.step({})) return 2;
            for (unsigned i = 0; i < 4; ++i) {
                const auto at = record + i * stride;
                const auto byte = (initial >> (24 - 8*i)) & 255u;
                core.poke32(at, (core.peek32(at) & ~255u) | byte);
            }
            core.poke32(volume, core.peek32(volume) | 1u);
            for (unsigned f = 0; f < expected.size(); ++f) {
                if (!core.step({})) return 2;
                if (!native) expected[f] = core.game_hash();
                else if (expected[f] != core.game_hash()) {
                    std::fprintf(stderr, "startup settings diverged at frame %u, initial uptime %u\\n", f+1, initial);
                    return 1;
                }
            }
            if ((core.peek32(volume + 3*stride) & 255) != 28) return 1;
        }
    }
    return 0;
}
}

int check_attract_startup()
{
    using namespace wwf;
    namespace P = eq::mproc;
    for (bool native : {false, true}) {
        std::string error;
        machine::Machine inspect;
        Core core;
        CoreConfig cfg;
        cfg.prog_dir = "../../xlat";
        cfg.gen_dir = "../../xlat/gen";
        cfg.img_dir = WWF_BENCH_IMAGES;
        cfg.natives = native;
        if (!inspect.init(cfg.prog_dir, error) || !core.init(cfg, error)) return 2;
        uint32_t slot = 0;
        const auto parent = core.symbol("ATTRACT::attract_mode.after_wipeout");
        const auto wake = core.symbol("ATTRACT::attract_mode.wake");
        const std::array<uint32_t, 2> waits = {core.symbol("UTIL::WIPEOUT.after_dirq_wait"),
                                               core.symbol("UTIL::WIPEOUT2.after_dirq_wait")};
        for (int f = 0; f <= 11; ++f) {
            if (!core.step({})) return 1;
            if (f == 0) slot = core.peek32(core.symbol("ACTIVE"));
            if (f == 1 || f == 2) {
                if (!core.save_state("attract_boot.state") || !inspect.load_state("attract_boot.state")) return 2;
                const auto sp = inspect.cpu.r[15];
                if (inspect.cpu.pc != core.symbol("dirqwlp") || core.peek32(sp) != waits[f-1] ||
                    core.peek32(sp + 32) != parent) {
                    std::fprintf(stderr, "attract wipe frame %d native=%d PC=%08x phase=%08x parent=%08x\n",
                                 f, native, inspect.cpu.pc, core.peek32(sp), core.peek32(sp + 32));
                    return 1;
                }
            }
            if (f >= 3 && f < 11 && (core.peek32(slot + P::PWAKE) != wake ||
                (core.peek32(slot + P::PTIME) & 0xffff) != static_cast<unsigned>(11-f))) {
                std::fprintf(stderr, "attract sleep frame %d native=%d wake=%08x time=%u\n", f, native,
                             core.peek32(slot + P::PWAKE), core.peek32(slot + P::PTIME) & 0xffff);
                return 1;
            }
            if (f == 11 && core.game_state() != 1) return 1;
        }
    }
    std::puts("Attract wipe returned through both display ticks and woke after eight ticks in both builds");
    return check_startup_settings();
}

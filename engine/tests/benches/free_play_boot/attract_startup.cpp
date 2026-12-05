#include "core.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>

namespace {
wwf::CoreConfig config(bool native)
{
    wwf::CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.natives = native;
    return cfg;
}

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
            const auto cfg = config(native);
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
    const char *snapshots[2][2] = {{"wipe_first_ref.state", "wipe_first_cpp.state"},
                                   {"wipe_last_ref.state", "wipe_last_cpp.state"}};
    std::array<uint64_t, 12> expected{};
    for (bool native : {false, true}) {
        std::string error;
        machine::Machine inspect;
        Core core;
        const auto cfg = config(native);
        if (!inspect.init(cfg.prog_dir, error) || !core.init(cfg, error)) return 2;
        uint32_t slot = 0;
        const auto parent = core.symbol("ATTRACT::attract_mode.after_wipeout");
        const auto wake = core.symbol("ATTRACT::attract_mode.wake");
        const std::array<uint32_t, 2> waits = {core.symbol("UTIL::WIPEOUT.after_dirq_wait"),
                                               core.symbol("UTIL::WIPEOUT2.after_dirq_wait")};
        for (int f = 0; f <= 11; ++f) {
            if (!core.step({})) return 1;
            if (!native) expected[f] = core.game_hash();
            else if (core.game_hash() != expected[f]) return 1;
            if (f == 0) slot = core.peek32(core.symbol("ACTIVE"));
            if (f == 1 || f == 2) {
                const auto file = snapshots[f-1][native];
                if (!core.save_state(file) || !inspect.load_state(file)) return 2;
                const auto sp = inspect.cpu.r[15];
                // The native wipe projects its continuation into FWM3.
                const auto next = gsp_read(&inspect.cpu, sp, 32), saved_parent = gsp_read(&inspect.cpu, sp + 32, 32);
                if (inspect.cpu.pc != core.symbol("dirqwlp") || next != waits[f-1] || saved_parent != parent) {
                    std::fprintf(stderr, "attract wipe frame %d native=%d PC=%08x phase=%08x parent=%08x\n",
                                 f, native, inspect.cpu.pc, next, saved_parent);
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
    for (int phase = 0; phase < 2; ++phase) {
        for (const auto file : snapshots[phase]) {
            for (bool native : {false, true}) {
                const auto cfg = config(native);
                std::string error;
                machine::Machine inspect;
                Core core;
                if (!inspect.init(cfg.prog_dir, error) || !core.init(cfg, error) || !core.load_state(file)) return 2;
                for (unsigned f = phase + 2; f < expected.size(); ++f) {
                    if (!core.step({}) || core.game_hash() != expected[f]) {
                        std::fprintf(stderr, "wipe replay %s native=%d diverged at frame %u\n", file, native, f);
                        return 1;
                    }
                }
                if (native) {
                    if (!core.load_state(file) || !inspect.load_state(file)) return 2;
                    const auto sp = inspect.cpu.r[15];
                    core.poke32(sp, 0);
                    core.poke32(sp + 32, 0);
                    for (unsigned f = phase + 2; f < expected.size(); ++f) {
                        if (!core.step({}) || core.game_hash() != expected[f]) {
                            std::fprintf(stderr, "wipe depends on guest return words in %s at frame %u\n", file, f);
                            return 1;
                        }
                    }
                }
                // Offset the ISR's next increment. A delivered interrupt with the same
                // timer must leave the caller in exactly the same phase for another frame.
                if (!core.load_state(file) || !inspect.load_state(file)) return 2;
                const auto timer = core.symbol("dirqtimer"), sp = inspect.cpu.r[15];
                const auto before = core.peek32(timer), continuation = gsp_read(&inspect.cpu, sp, 32);
                core.poke32(timer, (before & 0xffff0000u) | ((before - 1) & 0xffff));
                if (!core.step({}) || !core.save_state("wipe_held.state") || !inspect.load_state("wipe_held.state")) return 2;
                if (inspect.cpu.pc != core.symbol("dirqwlp") || inspect.cpu.r[15] != sp ||
                    gsp_read(&inspect.cpu, sp, 32) != continuation || ((core.peek32(timer) ^ before) & 0xffff)) {
                    std::fprintf(stderr, "wipe %s native=%d advanced with an unchanged timer\n", file, native);
                    return 1;
                }
                if (!core.step({}) || !core.save_state("wipe_held.state") || !inspect.load_state("wipe_held.state")) return 2;
                if (inspect.cpu.pc == core.symbol("dirqwlp") && inspect.cpu.r[15] == sp &&
                    gsp_read(&inspect.cpu, sp, 32) == continuation) return 1;
            }
            std::remove(file);
        }
    }
    std::remove("wipe_held.state");
    std::puts("Both wipe phases replayed on both builds; an unchanged timer postponed each transition by one frame");
    return check_startup_settings();
}

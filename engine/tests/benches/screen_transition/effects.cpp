#include "../screen_process.h"
#include "cmos_settings.h"
#include "game/display.h"
#include "game/screen_effects.h"
#include "machine/machine.h"
#include <fstream>
#include <string>

namespace wwf::game {
bool register_screen_scale(const SymbolLookup &, std::string &);
}

bool check_overlay_commands(bool reference);
bool check_standalone_logo_tables(bool reference);
bool check_standalone_button_wait(bool reference, bool reverse);
bool check_standalone_message_motion(bool reference, bool reverse);
bool check_standalone_combat_messages(bool reference, bool reverse);

namespace {
using namespace wwf;
using namespace wwf::game;
using screen_bench::Process;

#ifdef WWF_SCREEN_EFFECTS_REFERENCE
constexpr bool reference = true;
#else
constexpr bool reference = false;
#endif

template<class Value> void hash_values(uint64_t &hash, const Value *data, size_t count)
{
    for (size_t i = 0; i < count; ++i) hash = (hash ^ data[i]) * 1099511628211ull;
}

template<class Sample> bool compare_sample(std::fstream &stream, const Sample &observed, bool record)
{
    if (record) return bool(stream.write(reinterpret_cast<const char *>(&observed), sizeof(Sample)));
    Sample expected{};
    return stream.read(reinterpret_cast<char *>(&expected), sizeof(Sample)) && expected == observed;
}

bool compare_scale_draws()
{
    using namespace machine;
    std::fstream stream("screen_scale_draws.trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    Machine board;
    std::string error;
    if (!stream || !board.init("../../xlat", error)) return false;
    auto sym = [&](const char *name) { return board.symbol(name); };
    const auto capture = sym("__blk271#initcode");
    const auto init = board.cpu;
    constexpr auto scratch_offset = (eq::sys::SCRATCH - kRamBase) / 8;
    constexpr auto planes_offset = scratch_offset + 256 * 1024;
    constexpr auto planes_bytes = 128 * 1024 + 254 * kBitmapW;
    for (unsigned target : {0u, 256u}) {
        gsp_native_clear();
        if constexpr (!reference) {
            if (!register_screen_scale(sym, error)) return false;
        }
        game_ram_bytes = board.ram.data();
        board.cpu = init;
        auto *c = &board.cpu;
        c->r[SP] = 0x01178000;
        c->r[B0 + 2] = (target << 16) | 56;
        gsp_set_st(c, 0x30);
        std::fill(board.ram.begin() + planes_offset, board.ram.begin() + planes_offset + planes_bytes, 0x5e);
        for (size_t i = 0; i < board.fb.size(); ++i)
            board.fb[i] = static_cast<uint16_t>(i * 7499u ^ (i >> 6));
        const auto control = 0x943f | eq::sys::PALENB;
        board.write16(eq::sys::SYSCTRL, control);
        wr_word(c, sym("SYSCOPY"), control);
        auto overlay = capture;
        const auto state = "screen_scale_page_" + std::to_string(target) + ".state";
        for (unsigned scale : {0x160u, 0x168u, 0x18fu, 0x190u, 0x27du, 0x6fffu}) {
            c->r[B0] = 0x12345678;
            wr_word(c, sym("scrnscl"), scale);
            if (reference) {
                if (!call(c, overlay)) return false;
            } else {
                draw_screen_scale(c, overlay, target);
            }
            uint64_t hash = 14695981039346656037ull;
            hash_values(hash, board.fb.data(), board.fb.size());
            uint64_t planes_hash = 14695981039346656037ull;
            hash_values(planes_hash, board.ram.data() + planes_offset, planes_bytes);
            const std::array<uint64_t, 7> result{hash, planes_hash, board.sysctrl, board.dma[8],
                rd_word(c, sym("SYSCOPY")), rd_long(c, sym("dcode_p")), c->r[B0]};
            if (!compare_sample(stream, result, reference)) {
                std::fprintf(stderr, "scale draw differs for page %u and scale %#x\n", target, scale);
                for (auto value : result) std::fprintf(stderr, " %llx", static_cast<unsigned long long>(value));
                std::fputc('\n', stderr);
                return false;
            }
            if (overlay == capture) {
                if (reference ? !board.save_state(state) : !board.load_state(state)) return false;
            }
            overlay = rd_long(c, sym("dcode_p"));
            if (overlay != sym("scrn_scale")) return false;
        }
    }
    return true;
}

struct Route {
    const char *entry, *active_wake;
    enum Kind { dissolve, scale, logo, bars } kind;
    unsigned frames;
    unsigned loops = 0, press = 0, player = 0;
    bool skip_rotation = false;
    int bar_delay = 1;
};

uint32_t active_effect_slot(Process &run, const Route &route)
{
    for (auto slot = run.core.peek32(run.sym("ACTIVE")); slot; slot = run.core.peek32(slot)) {
        if (run.core.peek32(slot + eq::mproc::PWAKE) == run.sym(route.active_wake) &&
            (route.kind == Route::dissolve || slot == run.parent)) return slot;
    }
    return 0;
}

void seed_dissolve_page(Process &run)
{
    namespace S = eq::sys;
    constexpr auto page = 256 * S::SCRN_PTCH;
    for (const auto plane : {S::SYSCINIT, S::SYSCINIT & ~S::PALENB}) {
        run.core.poke32(S::SYSCTRL, plane);
        for (unsigned row = 0; row < 256; ++row) {
            const auto start = page + row * S::SCRN_PTCH + 56 * 8;
            for (unsigned word = 0; word < 100; ++word) {
                const auto sample = (1 + row * 100 + word) * 0x01020304u;
                run.core.poke32(start + word * 32, sample ^ (plane << 16));
            }
        }
    }
    run.core.poke32(S::SYSCTRL, S::SYSCINIT);
}

bool rejects_invalid_effect_state(Process &run, const Route &route, const std::string &state)
{
    if (!run.core.load_state(state)) return false;
    const auto slot = active_effect_slot(run, route);
    if (!slot) return false;
    run.word(slot + eq::mproc::PTIME, 1);
    const auto stack = run.core.peek32(slot + eq::mproc::PSPTR);
    if (route.kind == Route::dissolve) {
        constexpr auto invalid_count = screen_dissolve::kTableEntries / screen_dissolve::kBatchEntries + 1;
        run.core.poke32(stack, invalid_count);
    } else {
        run.core.poke32(stack + 32, 0x01000000u);
    }
    return !run.core.step({}) && !run.core.used_virtual_cpu() &&
        run.core.error().find("invalid presentation task continuation") != std::string::npos;
}

bool compare_process(const Route &route, bool resume_native)
{
    const bool record = reference && !resume_native;
    const auto name = std::string("screen_effects_") + route.entry + "_" + std::to_string(route.press) +
                      (route.kind == Route::bars && route.bar_delay < 0 ? "_top_down" : "");
    std::fstream stream(name + ".trace", std::ios::binary | (record ? std::ios::out : std::ios::in));
    Process run;
    if (!stream || !run.init(!reference, true) || !run.restore(route.entry)) return false;
    const auto first_frame = run.core.frame_count();
    if (route.kind != Route::dissolve) {
        // Keep unrelated ladder actors out of the standalone process snapshots.
        run.core.poke32(run.sym("ACTIVE"), run.parent);
        run.core.poke32(run.parent, 0);
    } else {
        // Preserve distinct content on the two pages while DISPLAYON is clear.
        run.word(run.sym("dpageflip"), 0);
    }
    if (route.kind == Route::scale) {
        run.word(run.sym("gndstat"), 0x8034);
        run.word(run.sym("dtype"), 2);
    }
    if (route.kind == Route::logo) {
        std::string error;
        if (!cmos_set_adjust(run.core, eq::audit::ADJMUSIC, route.loops == 1, error)) return false;
        run.word(run.sym("AMODE_LOOPS"), route.loops);
        run.word(run.sym("PSTATUS"), 0);
        run.core.poke32(run.sym("RAND"), 0xf0123456 + route.loops);
    }
    if (route.kind == Route::bars) {
        run.word(run.sym("DISPLAYON"), 1);
        run.word(run.sym("GAMSTATE"), eq::game::INSELECT);
        run.word(run.sym("WHAT_SPEED"), 8);
        run.core.poke32(run.parent + eq::mproc::PA9, static_cast<uint32_t>(route.bar_delay));
        const auto stack = run.core.peek32(run.parent + eq::mproc::PSPTR);
        run.core.poke32(stack, run.sym("ATTRACT::NEXT_HINT.after_open_screen_line"));
    }
    std::vector<Process::Tick> trace;
    bool flashed = false;

    auto compare = [&](unsigned frame) {
        if (route.kind == Route::dissolve && run.core.peek32(run.parent + eq::mproc::PWAKE) ==
                                            run.sym("SCREEN::BLOW_0_TO_1.wake4")) seed_dissolve_page(run);
        ArcadeInput input{};
        if (frame == route.press) input.player[route.player] = BTN_PUNCH;
        if (!run.step(input, trace) || (!reference && run.core.used_virtual_cpu())) {
            std::fprintf(stderr, "%s frame %u: %s\n", route.entry, frame, run.core.error().c_str());
            return false;
        }
        const auto &observed = trace.back();
        if (route.kind == Route::logo) flashed |= observed[1] == run.sym("ATTRACT::FLASH_WHITE.wake3");
        if (record) return compare_sample(stream, observed, true);
        Process::Tick expected{};
        if (!stream.read(reinterpret_cast<char *>(expected.data()), sizeof(expected))) return false;
        if (expected == observed) return true;
        std::fprintf(stderr, "%s frame %u diverged\n", route.entry, frame);
        for (size_t i = 0; i < observed.size(); ++i) if (observed[i] != expected[i])
            std::fprintf(stderr, "  field %zu: %llx != %llx\n", i, static_cast<unsigned long long>(observed[i]),
                         static_cast<unsigned long long>(expected[i]));
        return false;
    };
    const auto reference_state = name + "_reference.state";
    const auto native_state = name + "_native.state";
    unsigned saved_frame = 0;
    if (!resume_native) {
        for (unsigned frame = 1; frame <= route.frames; ++frame) {
            if (!compare(frame)) return false;
            if (!saved_frame && frame >= 4 && active_effect_slot(run, route)) {
                saved_frame = frame;
                if (!run.core.save_state(reference ? reference_state : native_state)) return false;
            }
        }
        if (!saved_frame || active_effect_slot(run, route) ||
            (route.kind == Route::scale && run.core.peek32(run.sym("dcode_p")) == run.sym("__blk271#initcode"))) {
            std::fprintf(stderr, "saved at %u, final overlay %08x, parent wake %08x\n", saved_frame,
                         run.core.peek32(run.sym("dcode_p")), run.core.peek32(run.parent + eq::mproc::PWAKE));
            return false;
        }
        if (route.kind == Route::logo && flashed == route.skip_rotation) {
            std::fprintf(stderr, "DCS frame %u reached the wrong exit, flash=%d\n", route.press, flashed);
            return false;
        }
        if (reference) return true;
    }
    if (!run.core.load_state(resume_native ? native_state : reference_state) || !active_effect_slot(run, route)) return false;
    saved_frame = static_cast<unsigned>(run.core.frame_count() - first_frame);
    if (!saved_frame || saved_frame >= route.frames) return false;
    stream.seekg(std::streamoff(saved_frame) * sizeof(Process::Tick));
    for (unsigned frame = saved_frame + 1; frame <= route.frames; ++frame)
        if (!compare(frame)) return false;
    if (!reference && (route.kind == Route::dissolve || route.kind == Route::scale) &&
        !rejects_invalid_effect_state(run, route, reference_state)) {
        std::fprintf(stderr, "%s did not reject invalid saved effect data: %s\n", route.entry, run.core.error().c_str());
        return false;
    }
    return true;
}
} // namespace

int main(int argc, char **)
{
    if (reference != (gsp_nmodules != 0)) return 2;
    if (argc == 1 && (!compare_scale_draws() || !check_overlay_commands(reference) ||
                      !check_standalone_logo_tables(reference))) return 1;
    const Route routes[] = {{"BLOW_0_TO_1", "SCREEN::next_copy.wake", Route::dissolve, 110},
                            {"scrn_scaleout", "DISPLAY::__blk271.lp.wake", Route::scale, 110},
                            {"DCS_LOGO", "ATTRACT::loop_it.wake1", Route::logo, 520},
                            {"DCS_LOGO", "ATTRACT::loop_it.wake1", Route::logo, 520, 1, 145, 0, true},
                            {"DCS_LOGO", "ATTRACT::loop_it.wake1", Route::logo, 520, 2, 308, 1, true},
                            {"DCS_LOGO", "ATTRACT::__blk215.lp.wake", Route::logo, 520, 2, 396, 1},
                            {"OPEN_SCREEN_LINE", "SCREEN::NO_SOUNDS2.wake", Route::bars, 36},
                            {"OPEN_SCREEN_LINE", "SCREEN::NO_SOUNDS.wake", Route::bars, 36, 0, 0, 0, false, -1}};
    for (const auto &route : routes) if (!compare_process(route, argc > 1)) {
        std::fprintf(stderr, "%s failed (%s)\n", route.entry, reference ? "original" : "standalone");
        return 1;
    }
    if (!check_standalone_button_wait(reference, argc > 1) || !check_standalone_message_motion(reference, argc > 1)) return 1;
    if (!check_standalone_combat_messages(reference, argc > 1)) return 1;
    if constexpr (!reference)
        std::printf("12 scaled draws and %zu display routes matched the original without CPU dispatch\n", std::size(routes));
    if constexpr (reference) {
        if (argc > 1) std::puts("Both builds resumed active dissolve, scale, logo and bar snapshots written by the other");
    }
    return 0;
}

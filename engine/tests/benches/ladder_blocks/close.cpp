#include "core.h"
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace wwf::game
{
bool register_ladder(const SymbolLookup &, std::string &);
bool register_images(const SymbolLookup &, std::string &);
bool register_ladder_logos(const SymbolLookup &, std::string &);
bool register_ladder_blocks(const SymbolLookup &, std::string &);
bool register_ladder_scroll(const SymbolLookup &, std::string &);
} // namespace wwf::game

namespace
{
using namespace wwf;
using namespace wwf::game;
namespace P = eq::mproc;

struct Tick {
    uint32_t delay, wake, stack, random;
    std::array<uint32_t, 4> process_registers;
    std::vector<uint8_t> ram;
    std::vector<int> sound;
    bool operator==(const Tick &b) const
    {
        return delay == b.delay && wake == b.wake && stack == b.stack && random == b.random &&
               process_registers == b.process_registers && ram == b.ram && sound == b.sound;
    }
};

template <typename Read> bool in_list(uint32_t object, uint32_t icon, Read next)
{
    for (size_t count = 0; object; ++count, object = next(object)) {
        if (object == icon) return true;
        if (count >= machine::kRamBytes / sizeof(uint32_t)) throw std::runtime_error("cycle in OBJLST");
    }
    return false;
}

bool run(machine::Machine &m, bool fast, bool nested, int enable_cpp_at, std::vector<Tick> &history)
{
    if (!m.load_state("ladder.state")) return false;
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    uint32_t proc = sym("PRCSTR");
    while (proc < sym("SPRCSTR") && rd_long(&c, proc + P::PWAKE) != sym("PROGRESS::STILL_PROGRESS.wake"))
        proc += P::PRCSIZ;
    if (proc >= sym("SPRCSTR")) return false;
    c.st_rest &= ~GSP_ST_IE;
    c.r[A13] = proc;
    c.r[A12] = rd_long(&c, proc + P::PSPTR);
    for (int reg : {A8, A9, A10, A11})
        c.r[reg] = rd_long(&c, proc + P::PA8 - (reg - A8) * 32);
    wr_long(&c, c.r[A12], kGspBack);
    auto button = sym("switches_cur");
    wr_long(&c, button, 0);
    wr_long(&c, button + 32, 0);
    gsp_wr(&c, button + rd_word(&c, sym("but_offs")), 3, fast ? 1 : 0);
    const auto list = sym("progress_icons") + 32;
    uint32_t icon = rd_long(&c, list);
    if (!icon) { // A match with no award: give the ladder one live sprite to remove.
        icon = rd_long(&c, sym("OBJLST"));
        wr_long(&c, list, icon);
        wr_long(&c, list + 32, 0);
    }
    auto icon_visible = [&] {
        return in_list(rd_long(&c, sym("OBJLST")), icon, [&](uint32_t address) { return rd_long(&c, address); });
    };
    if (!icon || !icon_visible()) return false;
    const auto system_stack = c.r[SP], sleeper = sym("PRCSLP"),
               finish = sym("PROGRESS::JUST_LOOK_FOR_POWERS.wake");
    std::vector<int> sounds;
    m.user = &sounds;
    m.sound_byte = [](void *s, int b) { static_cast<std::vector<int> *>(s)->push_back(b); };
    gsp_native_clear();
    uint32_t next = sym(nested ? "EXIT_PROGRESS" : "CLOSE_PROGRESS_SCREEN");
    const int slides = fast ? 10 : 20;
    std::vector<uint32_t> waits(slides, 1);
    if (!fast) waits.push_back(59);
    waits.push_back(10);
    waits.push_back(0); // Return to the caller.
    for (int step = 0; step < static_cast<int>(waits.size()); ++step) {
        if (step == enable_cpp_at) {
            std::string error;
            if (!register_ladder_logos(sym, error) || !register_ladder_blocks(sym, error) || !register_ladder_scroll(sym, error) ||
                !register_ladder(sym, error) || !register_images(sym, error)) return false;
        }
        const bool returning = next == finish;
        if (!gsp_run_until(&c, next, returning ? kGspBack : sleeper)) return false;
        next = returning ? kGspBack : gsp_pop(&c);
        const auto delay = returning ? 0u : c.r[A0];
        if (delay != waits[step] || icon_visible() != !(nested && returning)) return false;
        Tick t{delay, next, c.r[A12], m.hcount_seed, {c.r[A8], c.r[A9], c.r[A10], c.r[A11]}, m.ram, sounds};
        // The original and C++ use different inactive call slots. Keep all live A12 slots.
        auto clear = [&](uint32_t first, uint32_t last) {
            std::fill(t.ram.begin() + (first - machine::kRamBase) / 8,
                      t.ram.begin() + (last - machine::kRamBase) / 8, 0);
        };
        clear(proc + P::PSDATA, c.r[A12]);
        clear(system_stack - 8192, system_stack);
        history.push_back(std::move(t));
        if (returning) {
            if (enable_cpp_at >= 0 && !gsp_native_find(finish)->calls) return false;
            return step + 1 == static_cast<int>(waits.size());
        }
    }
    return false;
}

int deletion_frame(bool fast, bool cpp, std::vector<uint64_t> &frames, bool managed = false)
{
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.free_play = cfg.skip_selftest = managed;
    cfg.natives = cpp;
    Core game;
    std::string error;
    if (!game.init(cfg, error) || !game.load_state("ladder.state")) return -1;
    const auto list = game.symbol("OBJLST"), icons = game.symbol("progress_icons") + 32;
    auto icon = game.peek32(icons);
    if (!icon) {
        icon = game.peek32(list);
        if (!icon) return -1;
        game.poke32(icons, icon);
        game.poke32(icons + 32, 0);
    }
    const auto first_proc = game.symbol("PRCSTR"), end = game.symbol("SPRCSTR");
    auto proc = first_proc;
    while (proc < end && game.peek32(proc + P::PWAKE) != game.symbol("PROGRESS::STILL_PROGRESS.wake"))
        proc += P::PRCSIZ;
    if (proc >= end) return -1;
    bool final_wait_seen = false;
    ArcadeInput input{};
    if (fast) input.player[0] = BTN_PUNCH;
    for (int i = 0; i < 250; ++i) {
        const int frame = static_cast<int>(game.frame_count());
        if (!game.step(input)) return -1;
        frames.push_back(game.game_hash());
        final_wait_seen |= game.peek32(proc + P::PWAKE) == game.symbol("PROGRESS::JUST_LOOK_FOR_POWERS.wake");
        if (!in_list(game.peek32(list), icon, [&](uint32_t address) { return game.peek32(address); })) {
            if (managed && cpp) {
                const std::string label = "progress screen: spawned debris directly";
                const auto report = game.native_report();
                const auto mark = report.find(label);
                const auto bursts = mark == std::string::npos ? 0 : std::strtoul(report.c_str() + mark + label.size(), nullptr, 10);
                if (bursts != (fast ? 0 : 1) || game.used_virtual_cpu()) return -1;
            }
            return final_wait_seen ? frame : -1;
        }
    }
    return -1;
}
} // namespace

int check_close()
{
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    for (bool fast : {false, true})
        for (bool nested : {false, true}) {
            std::vector<Tick> original;
            if (!run(m, fast, nested, -1, original)) {
                std::fprintf(stderr, "original close failed: fast=%d nested=%d after %zu sleeps\n", fast, nested,
                             original.size());
                return 1;
            }
            for (int take_over : {0, 1, fast ? 11 : 22}) {
                std::vector<Tick> actual;
                if (!run(m, fast, nested, take_over, actual) || actual != original) {
                    const auto diff =
                        std::mismatch(actual.begin(), actual.end(), original.begin(), original.end());
                    std::fprintf(stderr, "close mismatch: fast=%d nested=%d takeover=%d step=%zu\n", fast, nested,
                                 take_over, size_t(diff.first - actual.begin()));
                    if (diff.first != actual.end() && diff.second != original.end()) {
                        auto b = std::mismatch(diff.first->ram.begin(), diff.first->ram.end(),
                                               diff.second->ram.begin());
                        if (b.first != diff.first->ram.end())
                            std::fprintf(stderr, "RAM %08x: %02x/%02x\n",
                                         unsigned(machine::kRamBase + (b.first - diff.first->ram.begin()) * 8),
                                         *b.first, *b.second);
                    }
                    return 1;
                }
            }
        }
    std::puts("12 original/native close paths matched at every sleep and return");
    for (bool fast : {false, true}) {
        std::vector<uint64_t> original, actual;
        const int frame = deletion_frame(fast, false, original);
        const int cpp_frame = deletion_frame(fast, true, actual);
        if (frame < 0 || frame != cpp_frame || original != actual) {
            std::fprintf(stderr, "icon removal mismatch: fast=%d frame=%d/%d\n", fast, frame, cpp_frame);
            return 1;
        }
        std::printf("%s close removed the icon on frame %d in both games\n", fast ? "fast" : "normal", frame);
    }
    std::vector<uint64_t> original, managed;
    const int frame = deletion_frame(false, false, original, true);
    const int cpp_frame = deletion_frame(false, true, managed, true);
    if (frame < 0 || frame != cpp_frame || original != managed) {
        std::fprintf(stderr, "direct debris mismatch: frame=%d/%d\n", frame, cpp_frame);
        return 1;
    }
    std::puts("Managed close matched every frame through direct debris, shake and icon removal");
    return 0;
}

#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace wwf::game;

struct Tick {
    std::vector<uint8_t> ram;
    std::array<uint32_t, 7> process; // A7 wake address, A8-A11, process stack and process pointer
    uint32_t random;
    std::vector<int> sound;
    bool operator==(const Tick &b) const {
        return process == b.process && ram == b.ram && random == b.random && sound == b.sound;
    }
};

bool run(machine::Machine &m, bool create, unsigned count, unsigned slot, unsigned character,
         unsigned buttons, uint32_t speed, std::vector<Tick> &history)
{
    if (!m.load_state("ladder.state")) return false;
    auto &c = m.cpu;
    auto sym = [&](const char *name) { return m.symbol(name); };
    c.st_rest &= ~GSP_ST_IE;
    const auto sp = c.r[SP];
    c.r[A13] = rd_long(&c, sym("process_ptrs"));
    if (!c.r[A13]) return false;
    c.r[A12] = rd_long(&c, c.r[A13] + eq::mproc::PSPTR);
    c.r[A8] = slot ? 2 : 1;
    c.r[A9] = slot & 1;
    c.r[A10] = slot;
    c.r[A11] = character;
    wr_word(&c, c.r[A13] + eq::plyr::PLYRNUM, slot);
    wr_word(&c, c.r[A13] + eq::plyr::WRESTLERNUM, character);
    wr_word(&c, sym("NUM_OPPS"), slot < 4 ? count : 1);
    wr_word(&c, sym("NUM_OLD_OPPS"), slot >= 4 ? count : 1);
    wr_word(&c, sym("PCNT"), 0xfeed);
    const auto switches = sym("switches_cur");
    wr_long(&c, switches, 0);
    wr_long(&c, switches + 32, 0);
    const auto player_buttons = switches + rd_word(&c, sym("but_offs"));
    const auto sleeper = sym("PRCLSP");
    auto next = sym(create ? "CREATE_TEMP_WRESTLER" : slot ? "DEAD_BODIES" : "RUNNING_MAN");
    std::vector<int> sound;
    m.user = &sound;
    m.sound_byte = [](void *p, int b) { static_cast<std::vector<int> *>(p)->push_back(b); };
    for (unsigned tick = 0; tick < 4; ++tick) {
        wr_long(&c, sym("TEMP_SPEED"), speed);
        gsp_wr(&c, player_buttons, 3, (buttons >> tick) & 1);
        if (!gsp_run_until(&c, next, sleeper) || c.r[A0] != 1 || c.r[SP] != sp) return false;
        next = c.r[A7];
        Tick sample{m.ram, {}, m.hcount_seed, sound};
        std::copy_n(c.r + A7, sample.process.size(), sample.process.begin());
        const auto end = (sp - machine::kRamBase) / 8;
        std::fill(sample.ram.begin() + end - 1024, sample.ram.begin() + end, 0);
        history.push_back(std::move(sample));
    }
    return true;
}
} // namespace

int check_lineup()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    gsp_native_clear();
    if (!native::register_all(sym, error)) return 2;
    const int registered = wwf::game::native_count();
    unsigned cases = 0;
    for (unsigned count : {1u, 2u, 3u}) {
        for (unsigned slot = 0; slot <= 6; ++slot) {
            if ((slot >= 4 ? slot - 3 : slot) > count) continue;
            for (unsigned character : {0u, 3u, 8u}) {
                for (unsigned buttons : {0u, 5u}) {
                    for (uint32_t speed : {0u, 0x40000u, 0xfffc0000u}) {
                        for (bool create : {false, true}) {
                            if (!create && slot > 0 && slot < 4) continue;
                            std::vector<Tick> orig, cpp;
                            wwf::game::set_native_count(0);
                            const bool ok = run(m, create, count, slot, character, buttons, speed, orig);
                            wwf::game::set_native_count(registered);
                            if (!ok || !run(m, create, count, slot, character, buttons, speed, cpp) || orig != cpp) {
                                const auto diff = std::mismatch(orig.begin(), orig.end(), cpp.begin(), cpp.end());
                                std::fprintf(stderr, "lineup mismatch: create=%d slot=%u count=%u char=%u buttons=%u speed=%x tick=%zu\n",
                                             create, slot, count, character, buttons, speed, size_t(diff.first - orig.begin()));
                                if (diff.first != orig.end() && diff.second != cpp.end()) {
                                    auto r = std::mismatch(diff.first->ram.begin(), diff.first->ram.end(), diff.second->ram.begin());
                                    if (r.first != diff.first->ram.end()) std::fprintf(stderr, "first RAM difference: %08x %02x/%02x\n",
                                        unsigned(machine::kRamBase + 8 * (r.first - diff.first->ram.begin())), *r.first, *r.second);
                                }
                                return 1;
                            }
                            ++cases;
                        }
                    }
                }
            }
        }
    }
    std::printf("%u temporary wrestler and lineup cases matched through four wakes\n", cases);
    return 0;
}

#include "../machine_compare.h"
#include "game/game.h"
#include "xlat/eq.h"

// read_switches against the translated routine: the roster of human and drone slots, the facing that mirrors the stick,
// the immobilize time and the empty slots. Every slot's fields, the stored controls and the final flags are compared.
namespace wwf::game {
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
}

namespace {

using namespace wwf;
using namespace game;
namespace P = eq::plyr;

struct Slot {
    bool human;
    unsigned player;      // human: the switch bank
    unsigned facing;      // bit 3 set: faces right
    unsigned immobile;
    unsigned drone[6];    // DRN_BUT, BUTDT, BUTUT, JOY, JOYDT, JOYUT
};

constexpr Slot slots[] = {
    {true, 0, 0x08, 0, {}},
    {false, 0, 0x08, 0, {0x0A, 0x02, 0x08, 0x05, 0x01, 0x04}},
    {true, 1, 0x00, 0, {}},
    {false, 1, 0x00, 7, {0x11, 0x00, 0x11, 0x09, 0x06, 0x03}},
    {true, 0, 0x00, 7, {}},
};

void seed_roster(machine::Machine &m, const Slot *roster, unsigned count, unsigned player_bits, unsigned switch_value,
                 unsigned stick_value)
{
    auto &c = m.cpu;
    const auto self = m.symbol("SPRCSTR");
    const auto table = m.symbol("process_ptrs");
    const auto current = m.symbol("switches_cur"), down = m.symbol("switches_down"), up = m.symbol("switches_up");
    for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) {
        const auto slot = i < count ? self + (i + 1) * eq::mproc::SPRCSIZ : 0u;
        wr_long(&c, table + i * 32, slot);
        if (!slot) continue;
        wr_word(&c, slot + P::PLYR_TYPE, roster[i].human ? 0 : 1);
        wr_word(&c, slot + P::PLYRNUM, roster[i].player);
        wr_word(&c, slot + P::FACING_DIR, roster[i].facing);
        wr_word(&c, slot + P::IMMOBILIZE_TIME, roster[i].immobile);
        for (unsigned k = 0; k < 6; ++k) wr_word(&c, slot + P::DRN_BUT + k * 0x10, roster[i].drone[k]);
    }
    for (unsigned player = 0; player < 2; ++player) {
        if (!(player_bits & (1u << player))) continue;
        const auto button = rd_word(&c, m.symbol("but_offs") + player * 16);
        const auto more = rd_word(&c, m.symbol("but_offs2") + player * 16);
        const auto stick = rd_word(&c, m.symbol("joy_offs") + player * 16);
        for (const auto base : {current, down, up}) {
            wr_word(&c, base + button, switch_value);
            wr_word(&c, base + more, switch_value >> 1);
            wr_word(&c, base + stick, stick_value);
        }
    }
}

}  // namespace

int check_switch_reading()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto blank = original.ram;
    unsigned cases = 0;

    for (unsigned count = 0; count <= 5; ++count)
        for (unsigned first : {0u, 1u, 3u})
            for (unsigned player_bits : {1u, 2u, 3u})
                for (unsigned switch_value : {0u, 0x1Fu, 0x13u, 0x0Cu})
                    for (unsigned stick_value : {0u, 0x05u, 0x0Fu}) {
                        Slot roster[5];
                        for (unsigned i = 0; i < 5; ++i) roster[i] = slots[(first + i) % 5];
                        for (auto *m : {&original, &port}) {
                            m->ram = blank;
                            game_ram_bytes = m->ram.data();
                            gsp_native_clear();
                            auto &c = m->cpu;
                            auto sym = [&](const char *name) { return m->symbol(name); };
                            for (auto &r : c.r) r = 0;
                            gsp_set_st(&c, 0x30);
                            c.r[SP] = eq::sys::STCKST;
                            seed_roster(*m, roster, count, player_bits, switch_value, stick_value);
                            if (m == &port && !register_wrestle_leaves(sym, error)) {
                                std::fprintf(stderr, "%s\n", error.c_str());
                                return 2;
                            }
                            const auto entry = sym("read_switches");
                            if (!entry || !call(&c, entry)) return m == &port ? 1 : 2;
                            if (m == &port && !gsp_native_find(entry)->calls) return 2;
                        }
                        if (!machine_comparison::same(original, port)) {
                            std::fprintf(stderr,
                                         "read_switches slots %u first %u players %u switches %02x stick %02x: "
                                         "ST %08x/%08x\n", count, first, player_bits, switch_value, stick_value,
                                         gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
                            return 1;
                        }
                        ++cases;
                    }
    std::printf("%u read_switches cases matched (human and drone slots, both facings, immobilized, empty slots)\n", cases);
    return 0;
}

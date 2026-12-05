#include "../machine_compare.h"
#include "../palette_fixture.h"
#include <fstream>
#include "game/palette.h"
#include "xlat/eq.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
enum Mode { hit, spare, reclaim, protected_reclaim, exhausted, null_source, reset };
constexpr Mode modes[] = {hit, spare, reclaim, protected_reclaim, exhausted, null_source, reset};
constexpr unsigned positions[] = {0, 1, 35, 79};
constexpr unsigned loads[] = {0, 3, eq::sys::NUMPALT};

uint32_t prepare_palette_case(machine::Machine &m, Mode mode, unsigned first, unsigned busy)
{
    auto &c = m.cpu;
    gsp_native_clear();
    game_ram_bytes = m.ram.data();
    gsp_set_st(&c, 0xf0000030);
    std::fill(m.ram.begin(), m.ram.end(), 0);
    m.restore_object_pool();
    m.restore_palette_state();
    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xdb0100u + 37 * i;
    c.r[SP] = eq::sys::STCKST;
    if (busy == eq::sys::NUMPALT) c.r[A2] |= 0x80000000u;
    auto sym = [&](const char *n) { return m.symbol(n); };
    const auto pool = sym("OBJSTR"), maps = sym("PALRAM"), colors = sym("FADERAM");
    const auto wanted = mode == null_source ? 0u : colors;
    wr_word(&c, colors, first + 2);
    for (unsigned i = 0; i < eq::sys::NUMPAL; ++i) {
        uint32_t ptr = 0xf0123000u + i * 128;
        if (i == first && (mode == spare || mode == null_source)) ptr = 0;
        if (i == first && mode == hit) ptr = wanted;
        wr_long(&c, maps + i * eq::sys::PALRSIZ, ptr);
    }
    if (mode == reclaim || mode == protected_reclaim || mode == exhausted) {
        const auto unused = first ? first : 1;
        if (mode == protected_reclaim) {
            wr_word(&c, sym("IGNORE_SPECIAL"), 1);
            wr_long(&c, sym("PAL_BLOC_START") + eq::progress_asm::P_WHICH_PAL,
                    rd_long(&c, maps + unused * eq::sys::PALRSIZ));
        }
        auto link = sym("BAKLST");
        for (unsigned i = 1; i < eq::sys::NUMPAL; ++i) {
            if (mode != exhausted && i == unused) continue;
            const auto object = pool + i * eq::display::OBSIZ;
            wr_long(&c, link, object);
            wr_word(&c, object + eq::display::OPAL, i * 0x101);
            link = object;
        }
    }
    for (unsigned i = 0; i < eq::sys::NUMPALT; ++i) {
        const auto slot = sym("PALTRAM") + i * eq::sys::PALTSIZ;
        const auto count = i + 1 == eq::sys::NUMPALT ? 0x8001u : i + 1;
        wr_word(&c, slot, i < busy ? count : 0);
        wr_long(&c, slot + eq::sys::PALSRC, 0x84012340u);
        wr_word(&c, slot + eq::sys::PALDEST, 7);
    }
    c.r[A0] = wanted;
    return wanted;
}
}

int check_allocation()
{
    std::array<machine::Machine, 3> machines;
    std::string error;
    for (auto &machine : machines) if (!machine.init("../../xlat", error)) return 2;
    unsigned runs = 0, direct_runs = 0;
    for (auto mode : modes)
        for (unsigned first : positions) for (unsigned busy : loads) {
            for (unsigned side = 0; side < (mode == reset ? 2u : 3u); ++side) {
                auto &m = machines[side];
                auto &c = m.cpu;
                const auto wanted = prepare_palette_case(m, mode, first, busy);
                auto sym = [&](const char *n) { return m.symbol(n); };
                const auto entry = sym(mode == reset ? "pal_init" : "pal_getf");
                if (side != 0 && !register_palette_allocation(sym,error)) return 2;
                if (side == 2) {
                    std::array<uint32_t, 32> registers;
                    std::copy_n(c.r, registers.size(), registers.begin());
                    const auto flags = gsp_get_st(&c);
                    const auto palette_code = allocate_foreground_palette(&c, wanted);
                    if (!std::equal(registers.begin(), registers.end(), c.r) || gsp_get_st(&c) != flags ||
                        palette_code != machines[0].cpu.r[A0] ||
                        !machine_comparison::same(machines[0], m, 256, UINT32_MAX, 0)) {
                        std::fprintf(stderr, "direct palette mode %u slot %u queue %u\n", mode, first, busy);
                        return 1;
                    }
                    ++direct_runs;
                } else {
                    if (!gsp_call(&c,entry)) return side == 0 ? 2 : 1;
                    if (side == 1 && !gsp_native_find(entry)->calls) return 2;
                }
            }
            const auto &a = machines[0], &b = machines[1];
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"palette allocation mode %u slot %u queue %u status %08x/%08x\n",
                             mode,first,busy,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            ++runs;
        }
    std::printf("%u complete palette allocations and resets matched; %u calls also matched the direct entry\n",
                runs, direct_runs);
    return 0;
}

int compare_palette_allocation_abi(bool reference)
{
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    std::fstream samples("palette_allocation.trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    if (!samples) return 2;
    auto compare = [&samples, reference](const auto &data) {
        if (reference) return bool(samples.write(reinterpret_cast<const char *>(data.data()), sizeof(data)));
        auto expected = data;
        return samples.read(reinterpret_cast<char *>(expected.data()), sizeof(expected)) && expected == data;
    };

    unsigned checked = 0;
    for (auto mode : modes) for (auto first : positions) for (auto busy : loads) {
        const auto source = prepare_palette_case(m, mode, first, busy);
        auto &c = m.cpu;
        const auto sym = [&](const char *name) { return m.symbol(name); };
        if (reference) {
            if (!gsp_call(&c, sym(mode == reset ? "pal_init" : "pal_getf"))) return 2;
        } else {
            bind_palette_allocation({sym, error});
            if (!error.empty()) return 2;
            if (mode == reset) reset_game_palettes(&c);
            else {
                const auto slot = load_game_palette(&c, source);
                if (bool(slot) == bool(c.z) || (slot ? slot->color_map() : 0) != c.r[A0]) return 1;
            }
        }

        std::array<uint32_t, 33> registers;
        std::copy_n(c.r, 32, registers.begin());
        registers.back() = gsp_get_st(&c);
        if (!compare(registers) || !compare(palette_fixture::state(m))) {
            std::fprintf(stderr, "palette allocation ABI diverged, mode %u slot %u queue %u\n", mode, first, busy);
            return 1;
        }
        ++checked;
    }
    if (!reference) std::printf("%u standalone allocations and resets matched original results, registers and palette memory\n", checked);
    return 0;
}

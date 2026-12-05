#include "../machine_compare.h"
#include "game/palette.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace wwf::game;
namespace P = eq::sys;

int check_fields(machine::Machine &ref, machine::Machine &candidate)
{
    const auto base = candidate.cpu.palette_ram_base;
    const auto shadow = candidate.ram.begin() + (base - machine::kRamBase) / 8;
    constexpr uint8_t poison = 0xb9;
    std::fill_n(shadow, PaletteState::bytes, poison);
    unsigned checked = 0;
    for (unsigned i = 0; i <= PaletteState::banks + PaletteState::capacity; ++i) {
        const auto boundary = i < PaletteState::banks ? base + 32 * i :
            base + 32 * PaletteState::banks + 64 * (i - PaletteState::banks);
        for (int offset : {-31, -9, -1, 0, 3, 15, 16, 31, 32, 47, 48, 63})
            for (int width : {1, 7, 8, 16, 27, 32}) {
                const auto addr = boundary + offset;
                const auto value = addr * 0xeb269bdu + static_cast<uint32_t>(width);
                game_ram_bytes = ref.ram.data();
                gsp_wr(&ref.cpu, addr, width, value);
                const auto expected = gsp_rd(&ref.cpu, addr, width);
                game_ram_bytes = candidate.ram.data();
                gsp_wr(&candidate.cpu, addr, width, value);
                if (gsp_rd(&candidate.cpu, addr, width) != expected) {
                    std::fprintf(stderr, "Palette projection differs at %08x width %d\n", addr, width);
                    return 1;
                }
                ++checked;
            }
    }
    if (!machine_comparison::same_ram(ref.ram, candidate) ||
        !std::all_of(shadow, shadow + PaletteState::bytes, [poison](uint8_t byte) { return byte == poison; })) {
        std::fputs("Palette projection differs or touched legacy backing\n", stderr);
        return 1;
    }
    std::printf("%u field accesses matched across all palette banks, transfers and boundaries\n", checked);
    return 0;
}

void populate_frame(machine::Machine &m)
{
    auto *c = &m.cpu;
    game_ram_bytes = m.ram.data();
    c->r[SP] = P::STCKST;
    gsp_set_st(c, 0x30);
    const auto commands = m.symbol("PALTRAM"), colors = m.symbol("FADERAM") + 1024;
    for (unsigned i = 0; i < 4; ++i) {
        wr_word(c, colors + 16 * i, 0x8111u * (i + 1));
        wr_long(c, commands + P::PALTSIZ * i + P::PALSRC, colors + 16 * i);
        wr_word(c, commands + P::PALTSIZ * i + P::PALDEST, 17);
        wr_word(c, commands + P::PALTSIZ * i, i == 2 ? 0 : 1);
    }
}
} // namespace

int check_storage()
{
    machine::Machine ref, candidate;
    std::string error;
    if (!ref.init("../../xlat", error) || !candidate.init("../../xlat", error) ||
        !candidate.bind_palette_state(error)) return 2;
    if (const auto fail = check_fields(ref, candidate)) return fail;

    ref.palettes = {};
    candidate.palettes = {};
    const auto base = ref.symbol("PALRAM");
    std::fill_n(ref.ram.begin() + (base - machine::kRamBase) / 8, PaletteState::bytes, uint8_t{0});
    for (auto *m : {&ref, &candidate}) populate_frame(*m);
    const auto entry = ref.symbol("pal_transfer");
    constexpr char path[] = "palette_pending.state";
    constexpr uint16_t result = 0x0222;
    for (auto *source : {&ref, &candidate}) {
        if (!source->save_state(path)) return 2;
        for (bool cpp : {false, true}) {
            machine::Machine loaded;
            if (!loaded.init("../../xlat", error) || (cpp && !loaded.bind_palette_state(error)) ||
                !loaded.load_state(path)) return 2;
            game_ram_bytes = loaded.ram.data();
            gsp_native_clear();
            const SymbolLookup sym = [&](const char *name) { return loaded.symbol(name); };
            bind_palette_queue({sym, error});
            loaded.direct_video = cpp;
            if (cpp) transfer_pending_palettes(&loaded.cpu);
            else if (!gsp_call(&loaded.cpu, entry)) return 2;
            const auto commands = sym("PALTRAM");
            if (loaded.colram[17] != result ||
                gsp_rd(&loaded.cpu, commands, 16) || gsp_rd(&loaded.cpu, commands + P::PALTSIZ, 16) ||
                gsp_rd(&loaded.cpu, commands + 3 * P::PALTSIZ, 16) != 1) {
                std::fprintf(stderr, "Palette FWM3 prefix order differs after load, renderer=%d color=%04x\n",
                             cpp, loaded.colram[17]);
                return 1;
            }
        }
    }
    std::remove(path);
    std::puts("Four FWM3 loads applied overlapping colors in order and stopped at the first empty transfer");
    return 0;
}

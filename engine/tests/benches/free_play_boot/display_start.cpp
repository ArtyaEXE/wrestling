#include "../machine_compare.h"
#include "game/display.h"
#include "xlat/eq.h"
#include <iterator>

int check_display_start()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    const SymbolLookup lookup = [&](const char *name) { return port.symbol(name); };
    if (!bind_display_dma({lookup, error})) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    gsp_native_clear();
    for (auto pixels : {DisplayPixels::clear, DisplayPixels::preserve}) {
        for (bool pixel_plane : {true, false}) {
            for (auto *m : {&original, &port}) {
                std::fill(m->ram.begin(), m->ram.end(), 0xa5);
                std::fill(m->fb.begin(), m->fb.end(), 0xabcd);
                std::fill(std::begin(m->dma), std::end(m->dma), 0x8765);
                std::fill(std::begin(m->cpu.r), std::end(m->cpu.r), 0x13572468u);
                m->cmapsel = m->win_l = m->win_r = m->win_t = m->win_b = 99;
                m->sysctrl = pixel_plane ? (eq::sys::SYSCINIT | eq::sys::WPIROM) : 0;
                m->cpu.io[0x11] = 0;
                m->cpu.io[0x12] = GSP_INT_X1;
                gsp_set_st(&m->cpu, 0xb0000030u | GSP_ST_IE);
                m->cpu.r[SP] = eq::sys::STCKST;
            }
            game_ram_bytes = original.ram.data();
            if (!call(&original.cpu, original.symbol(pixels == DisplayPixels::clear ? "display_init" : "SPECIAL_DISPLAY_INIT"))) return 2;
            game_ram_bytes = port.ram.data();
            initialize_game_display(&port.cpu, pixels);

            // Only the reference pushes the outer return, saved status and clear_objs return.
            if (!machine_comparison::same(original, port, 12)) return 1;
            const auto pixel = std::mismatch(original.fb.begin(), original.fb.end(), port.fb.begin());
            if (pixel.first != original.fb.end()) {
                std::fprintf(stderr, "display pixel %zu: %04x/%04x\n",
                             size_t(pixel.first - original.fb.begin()), *pixel.first, *pixel.second);
                return 1;
            }
            if (!std::equal(std::begin(original.cpu.io), std::end(original.cpu.io), port.cpu.io) ||
                !std::equal(std::begin(original.dma), std::end(original.dma), port.dma) ||
                original.win_l != port.win_l || original.win_r != port.win_r ||
                original.win_t != port.win_t || original.win_b != port.win_b ||
                original.cmapsel != port.cmapsel || original.sysctrl != port.sysctrl) {
                std::fprintf(stderr, "display registers differ\n");
                return 1;
            }
        }
    }
    std::puts("display startup matched with dirty object lists, framebuffer and DMA registers on both planes");
    return 0;
}

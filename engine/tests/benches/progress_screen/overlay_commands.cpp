#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include <cstdio>
#include <fstream>

namespace {
using namespace wwf;
using namespace wwf::game;
using Command = std::array<uint16_t, 12>;

void seed_draws(gsp_t *c, const SymbolLookup &sym, unsigned layout)
{
    const auto lines = sym("LINE_1");
    wr_long(c, sym("LINE_START"), lines + 64 * (layout & 1));
    wr_word(c, sym("which_pal"), 0x5103);
    const int extents[]{-1, 0, 3, 50, 93, 128, 253, 256, 399, 400};
    for (unsigned bar = 0; bar < 8; ++bar) {
        wr_long(c, lines + 64 * bar, (0xfff0u + 17 * bar) << 16);
        wr_long(c, lines + 64 * bar + 32, static_cast<uint32_t>(extents[(bar + 3 * layout) % 10]) << 16);
    }
    constexpr uint32_t palette = 0x01168000;
    wr_word(c, palette + 32, 0x007b);
    wr_long(c, sym("SCREEN_SHAKE"), 0x0002ffff);
    const auto blocks = sym("PROG_BLOC_START");
    for (unsigned index = 0; index < 54; ++index) {
        const auto slot = blocks + index * 192;
        wr_long(c, slot, (index % 3 == 0 || index == 53) ? 0x80010001 : 0x10001);
        wr_long(c, slot + 32, (index % 5 || index == 53) ? 0x345 + 127 * index : 0);
        wr_long(c, slot + 64, 0x0012ffebu + (index << 16) + index);
        wr_long(c, slot + 96, 0x00020004 + index);
        wr_long(c, slot + 128, palette);
    }
}
} // namespace

bool check_overlay_commands(bool reference)
{
    std::fstream stream("overlay_commands.trace", std::ios::binary | (reference ? std::ios::out : std::ios::in));
    machine::Machine board;
    std::string error;
    if (!stream || !board.init("../../xlat", error)) return false;
    SymbolLookup sym = [&](const char *name) { return board.symbol(name); };
    auto *c = &board.cpu;
    const auto initial = *c;
    std::vector<Command> draws;
    board.user = &draws;
    board.dma_draw = [](void *user, const uint16_t *words) {
        Command draw{};
        std::copy_n(words, draw.size(), draw.begin());
        static_cast<std::vector<Command> *>(user)->push_back(draw);
    };
    const auto queue = sym("DMAQ");
    constexpr DisplayPage pages[]{{56, 0}, {56, 256}, {3, 256}, {65535, 0}};
    unsigned cases = 0;
    for (auto name : {"LINES", "LINES_VERT", "BLAST_OUT_PROGRESS_TRANS"}) {
        for (const auto page : pages) for (unsigned layout : {0u, 1u, 2u}) for (bool pending : {false, true}) {
            gsp_native_clear();
            if (!reference && (!register_display_dma(sym, error) || !register_progress_overlays({sym, error})))
                return false;
            *c = initial;
            c->trace = nullptr;
            game_ram_bytes = board.ram.data();
            gsp_set_st(c, 0x30);
            board.process_frame.phase = ProcessFrame::external;
            c->r[SP] = eq::sys::STCKST;
            const unsigned queued = pending ? 3 : 0;
            const auto append_cursor = queue - queued * DrawCommand::bits;
            c->r[A4] = append_cursor;
            c->r[B0 + 14] = queue;
            if (!reference) {
                board.draws.active = true;
                board.draws.next = 0;
                board.draws.submitted = queued;
            }
            c->r[B0 + 2] = reference ? ((page.y << 16) | page.x) : 0xbeefcafe;
            c->r[B0 + 11] = eq::sys::DMACTRL;
            c->r[B0 + 12] = eq::sys::DMAREGS;
            c->r[B0 + 13] = pending ? 2 : UINT32_MAX;
            std::fill_n(board.dma, 16, 0);
            draws.clear();
            seed_draws(c, sym, layout);
            const auto address = sym(name);
            if (reference) {
                if (!call(c, address)) {
                    std::fprintf(stderr, "%s original stopped at %08x pending %d: %s\n",
                                 name, c->pc, pending, c->fault ? c->fault : "no recorded fault");
                    return false;
                }
            } else {
                const auto draw = find_display_overlay(address);
                if (!draw || !draw(c, page) || c->traps || c->executed) {
                    std::fprintf(stderr, "%s standalone renderer failed on page %u,%u pending %d at %08x\n",
                                 name, page.x, page.y, pending, c->pc);
                    return false;
                }
            }
            const auto words = (append_cursor - c->r[A4]) / 32;
            if (!words || words > 54 * 6 || pending != draws.empty()) {
                std::fprintf(stderr, "%s queue contains %u words and %zu draws, pending %d\n",
                             name, words, draws.size(), pending);
                return false;
            }
            // Hash the queue in submission order and the actual blits in DMA order.
            uint64_t hash = 14695981039346656037ull;
            for (uint32_t cursor = append_cursor; cursor != c->r[A4];) {
                cursor -= 32;
                hash = (hash ^ rd_long(c, cursor)) * 1099511628211ull;
            }
            for (const auto &draw : draws)
                for (const auto word : draw) hash = (hash ^ word) * 1099511628211ull;
            const std::array<uint64_t, 6> result{hash, words, draws.size(), c->r[B0 + 13], c->r[B0 + 14], c->io[0x11]};
            if (reference) {
                if (!stream.write(reinterpret_cast<const char *>(result.data()), sizeof(result))) return false;
            } else {
                std::array<uint64_t, 6> expected{};
                if (!stream.read(reinterpret_cast<char *>(expected.data()), sizeof(expected)) || expected != result) {
                    std::fprintf(stderr, "%s command order differs on page %u,%u layout %u pending %d\n",
                                 name, page.x, page.y, layout, pending);
                    return false;
                }
            }
            ++cases;
        }
    }
    if (!reference) std::printf("%u overlay cases matched queue words and DMA draws in order\n", cases);
    return true;
}

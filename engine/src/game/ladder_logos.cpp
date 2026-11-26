// PROGRESS.ASM: place the player and opponent logos in the ladder's display blocks.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
constexpr uint32_t kStride = 192, kDestination = 64, kLeft = uint32_t(-200), kRight = 400, kChallenge = 9;
struct { uint32_t table, status, p1, p2, rumble, opponents, ladder, final_eight; } logos;
native::Probe versus("SETUP_LOGOS: head to head"), rumble("SETUP_LOGOS: rumble pair"),
              ladder("SETUP_LOGOS: ladder opponents"), challenge("SETUP_LOGOS: final challenge");

uint32_t lookup(gsp_t *c, uint32_t index) { return rd_long(c, logos.table + index * 32); }

bool place_panel(gsp_t *c, uint32_t image, uint32_t left, uint32_t top, uint32_t height)
{
    c->r[A1] = image;
    {
        const Frame frame(c);
        if (!init_ladder_block_image(c)) return false;
    }
    const auto x = left + ((200u - rd_word(c, image + eq::sys::ISIZEX)) >> 1);
    const auto y = height ? top + ((height - rd_word(c, image + eq::sys::ISIZEY)) >> 1) : 0;
    wr_long(c, c->r[A2] + kDestination, (y << 16) | (x & 0xffffu));
    c->r[A2] += kStride;
    return true;
}
} // namespace

bool setup_ladder_logos(gsp_t *c)
{
    const auto status = rd_word(c, logos.status);
    const auto p1 = rd_word(c, logos.p1), p2 = rd_word(c, logos.p2);
    if (status == 3 && rd_word(c, logos.rumble)) {
        native::hit(rumble);
        return place_panel(c, lookup(c, p1), kLeft, 0, 128) && place_panel(c, lookup(c, p2), kLeft, 128, 128) &&
               place_panel(c, lookup(c, kChallenge), kRight, 0, 255);
    }
    const bool second = status && !(status & 1);
    if (!place_panel(c, lookup(c, second ? p2 : p1), second ? kRight : kLeft, 0, 255)) return false;
    if (status == 3) {
        native::hit(versus);
        return place_panel(c, lookup(c, p2), kRight, 0, 255);
    }
    native::hit(ladder);
    const auto first = c->r[A2];
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], first);
    if (!call(c, logos.final_eight)) return false;
    const bool final = c->c;
    if (final) native::hit(challenge);
    const auto count = final ? 1u : rd_word(c, logos.opponents);
    auto indices = final ? kChallenge : rd_long(c, rd_long(c, logos.ladder));
    uint32_t total_height = uint32_t(-15);
    {
        const Frame saved_status(c); // PUSHST stays on the stack during palette allocation for every opponent.
        for (unsigned i = 0; i < count; ++i) {
            const auto image = lookup(c, indices & 255);
            if (!place_panel(c, image, second ? kLeft : kRight, 0, 0)) return false;
            total_height += rd_word(c, image + eq::sys::ISIZEY) + 15;
            indices >>= 8;
        }
    }
    c->r[A12] += 32;
    auto y = (255u - total_height) >> 1;
    for (unsigned i = 0; i < count; ++i) {
        const auto block = first + i * kStride;
        wr_word(c, block + kDestination + 16, y);
        c->r[A9] = rd_word(c, block + 96 + 16); // height copied from ISIZEY by INIT_BLOC_STUFF
        y += c->r[A9] + 15;
    }
    c->r[A10] = indices;
    c->r[A11] = y;
    return true;
}

bool register_ladder_logos(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    logos = {s("LOGO_IMAGE_TABLE"), s("PSTATUS"), s("index1"), s("index2"), s("royal_rumble"),
             s("NUM_OPPS"), s("CURRENT_LADDER"), s("is_8_on_1")};
    const auto entry = s("SETUP_LOGOS");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry, 1, [](gsp_t *c){return setup_ladder_logos(c) ? returns(c) : 1;}, "SETUP_LOGOS")) {
        error = "cannot register ladder logos";
        return false;
    }
    return true;
}
} // namespace wwf::game

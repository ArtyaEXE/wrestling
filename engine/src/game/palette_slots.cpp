// PAL.ASM allocation table and PROGRESS.ASM ladder palette reservations.
#include "game/palette_data.h"
#include "game/objects.h"
#include "game/object_pool.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace palette_storage {
Lists lists;
native::Probe clean("pal_clean"), freed("pal_clean: a palette freed"), protected_slot("pal_clean: ladder reservation");
}
namespace {
namespace P = eq::sys;
using namespace palette_storage;

bool ladder_uses_palette(gsp_t *c, uint32_t source)
{
    namespace L = eq::progress_asm;
    for (unsigned i = 0; i < L::NUM_PAL_BLOC; ++i) {
        const auto address = lists.ladder + i * L::P_SIZE;
        if (const auto palette = rd_long(c, address + L::P_WHICH_PAL); palette && palette == source) return true;
    }
    return false;
}

bool list_uses_palette(gsp_t *c, uint32_t list, uint32_t color_map, uint16_t &last_color)
{
    for (auto object = next_object_slot(c, list); object; object = next_object_slot(c, object)) {
        const auto *sprite = scene_object(c, object);
        last_color = sprite ? sprite->palette.get() : static_cast<uint16_t>(read_raw(c, object + eq::display::OPAL, 16));
        if (last_color == color_map) return true;
    }
    return false;
}
}

std::optional<PaletteSlot> find_palette_slot(gsp_t *c, uint32_t source)
{
    for (unsigned bank = 0; bank < P::NUMPAL; ++bank) {
        const auto address = lists.palettes + bank * P::PALRSIZ;
        if (palette_source(c, bank, address) == source) return PaletteSlot{address, bank};
    }
    return std::nullopt;
}

void bind_palette_lists(const Symbols &s)
{
    lists = {s("PALRAM"), s("OBJLST"), s("BAKLST"), s("IGNORE_SPECIAL"), s("PAL_BLOC_START")};
}

uint16_t reclaim_unused_palettes(gsp_t *c)
{
    native::hit(clean);
    uint16_t last_color = 0;
    for (unsigned i = 1; i < P::NUMPAL; ++i) {
        const auto slot = lists.palettes + i * P::PALRSIZ;
        const auto color_map = i * 0x101;
        if (list_uses_palette(c, lists.foreground, color_map, last_color) ||
            list_uses_palette(c, lists.background, color_map, last_color)) continue;
        last_color = static_cast<uint16_t>(read_raw(c, lists.keep_ladder, 16));
        if (last_color && ladder_uses_palette(c, palette_source(c, i, slot))) {
            native::hit(protected_slot);
            continue;
        }
        native::hit(freed);
        set_palette_source(c, i, slot, 0);
    }
    return last_color;
}
}

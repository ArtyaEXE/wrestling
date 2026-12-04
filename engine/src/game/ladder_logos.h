#pragma once
#include "game/game.h"

namespace wwf::game {
// Shared placement code advances the block cursor. Only the registered entry projects it to A2.
struct LadderLogoTarget {
    uint32_t block;
    bool legacy;
    bool place_image(gsp_t *c, uint32_t image, bool opponent);
    bool begin_opponents(gsp_t *c) const;
    void finish_opponents(gsp_t *c, uint32_t count, uint32_t remaining, uint32_t bottom, uint32_t last_height) const;
};

bool render_ladder_logos(gsp_t *c, LadderLogoTarget target);
bool setup_ladder_logos(gsp_t *c, uint32_t first_block);
bool register_ladder_logos(const SymbolLookup &sym, std::string &error);
}

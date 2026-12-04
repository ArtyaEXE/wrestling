#pragma once
#include "game/mproc.h"
#include "game/palette.h"

namespace wwf::game {
enum class PaletteFade { up, down, up_half, down_half, configured };
void bind_fade_data(const Symbols &s);
ProcessLocals begin_palette_fade(gsp_t *c, PaletteFade range, ProcessLocals locals);
std::optional<ProcessLocals> advance_palette_fade(gsp_t *c, ProcessLocals locals);

struct PaletteBinding { uint32_t slot, source; };
std::optional<PaletteBinding> start_table_cycle(gsp_t *c, ProcessTask &task);
bool queue_table_cycle(gsp_t *c, const ProcessTask &task, PaletteBinding binding);
void advance_table_cycle(gsp_t *c, ProcessTask &task);
bool start_buffer_cycle(gsp_t *c, ProcessTask &task);
void queue_buffer_cycle(gsp_t *c, ProcessTask &task);

struct SkirtPalettes { uint32_t choice, sources, destinations, ranges, retry, sleep, die; };
extern SkirtPalettes skirts;
void observe_skirt_upload();
void observe_skirt_retry();
bool start_skirt_palettes(gsp_t *c, ProcessLocals &locals, bool reapply);
std::optional<PaletteTransfer> advance_skirt_palettes(gsp_t *c, ProcessLocals &locals,
                                                    std::optional<PaletteTransfer> pending);
bool register_skirt_tasks(const Symbols &s);
}

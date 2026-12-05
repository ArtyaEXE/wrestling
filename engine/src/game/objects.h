#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
enum class ObjectList { foreground, background };
struct SceneObject;
SceneObject *scene_object(gsp_t *c, uint32_t address);
uint32_t next_object_slot(gsp_t *c, uint32_t link, unsigned width = 32);
void set_object_link(gsp_t *c, uint32_t link, uint32_t next, unsigned width = 32);
uint32_t object_y(gsp_t *c, uint32_t slot, unsigned width = 0);
uint32_t object_depth(gsp_t *c, uint32_t slot, unsigned width = 0);
bool set_sprite_image(gsp_t *c);
bool replace_sprite_image(gsp_t *c);
bool begin_object(gsp_t *c);
struct SpriteStart {
    uint32_t image, flags, id, x, y, depth, x_velocity, y_velocity;
};
uint32_t add_foreground_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start);
std::optional<uint32_t> create_foreground_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start,
                                                 uint32_t caller = kGspBack, unsigned depth = 1);
std::optional<uint32_t> add_palette_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start, uint32_t palette,
                                           uint32_t caller = kGspBack, unsigned depth = 1);
bool change_object_image(gsp_t *c, uint32_t object, uint32_t image, uint32_t caller, unsigned caller_slots);
void stop_score_objects(gsp_t *c);
bool scroll_score_objects(gsp_t *c);
bool clip_score_objects(gsp_t *c);
bool begin_table_object(gsp_t *c);
void delete_objects_by_id(gsp_t *c, uint32_t id);
bool begin_palette_object(gsp_t *c);
bool begin_world_object(gsp_t *c);
bool begin_world_palette_object(gsp_t *c);
bool allocate_sprite_slot(gsp_t *c);
void bind_object_lists(const Symbols &s);
void insert_object(gsp_t *c, ObjectList list);
bool delete_object(gsp_t *c, uint32_t object, ObjectList list = ObjectList::foreground);
bool remove_foreground_object(gsp_t *c, uint32_t object, unsigned depth = 1, uint32_t caller = kGspBack);
bool register_object_lists(const SymbolLookup &sym, std::string &error);
// GANIOF: a6 / a7 the anipt offsets * 64K of image a1 (size a2) with flags a4.
void image_offset(gsp_t *c);
// object_animation.cpp (DISPLAY.ASM)
bool animate_object(gsp_t *c);
void bind_quick_object_animation(const Symbols &s);
bool quick_animate_object(gsp_t *c);
void place_by_anipt(gsp_t *c);
void add_world_position(gsp_t *c);
bool register_object_animation(const SymbolLookup &sym, std::string &error);
bool register_object_strings(const SymbolLookup &sym, std::string &error);
bool centred_string_now(gsp_t *c, bool multi);  // JSRP STRCNRMO_2 / _1 with a0 = 0
bool register_screen_scale(const SymbolLookup &sym, std::string &error);
}

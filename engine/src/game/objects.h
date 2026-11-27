#pragma once
#include "game/game.h"

namespace wwf::game {
enum class ObjectList { foreground, background };
bool set_sprite_image(gsp_t *c);
bool replace_sprite_image(gsp_t *c);
bool begin_object(gsp_t *c);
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
inline bool remove_foreground_object(gsp_t *c) { return delete_object(c, c->r[A0]); }
bool register_object_lists(const SymbolLookup &sym, std::string &error);
}

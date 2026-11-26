#pragma once
#include "game/game.h"

namespace wwf::game {
enum class ObjectList { foreground, background };
bool begin_object(gsp_t *c);
bool begin_table_object(gsp_t *c);
void delete_objects_by_id(gsp_t *c, uint32_t id);
bool begin_palette_object(gsp_t *c);
bool begin_world_object(gsp_t *c);
bool begin_world_palette_object(gsp_t *c);
void bind_object_lists(const Symbols &s);
void insert_object(gsp_t *c, ObjectList list);
bool delete_object(gsp_t *c, uint32_t object, ObjectList list = ObjectList::foreground);
// A direct call retains the original call depth for palette and diagnostic routines.
template<bool (*Routine)(gsp_t *)>
bool call_object(gsp_t *c, std::initializer_list<std::pair<int, uint32_t>> regs = {}, unsigned depth = 1)
{
    for (auto [reg, value] : regs) c->r[reg] = value;
    const auto sp = c->r[SP];
    c->r[SP] -= (depth - 1) * 32;
    gsp_push(c, kGspBack);
    const bool ok = Routine(c);
    if (ok) c->r[SP] = sp;
    return ok;
}
inline bool remove_foreground_object(gsp_t *c) { return delete_object(c, c->r[A0]); }
bool register_object_lists(const SymbolLookup &sym, std::string &error);
}

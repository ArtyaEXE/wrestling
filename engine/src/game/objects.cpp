// DISPLAY.ASM: the links in each object slot are also the links of the free list.
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
struct { uint32_t free, foreground, background, error; } pool;
native::Probe allocated("GETOBJ: allocated"), exhausted("GETOBJ: none free"), freed("FREEOBJ: returned"),
    foreground("INSOBJ: an object in"), background("INSBOBJ: a background object in"),
    deleted("DELOBJ: an object deleted"), missing("DELOBJ: not on the list");

// Links are guest bit addresses so the original renderer and saved games see the same slots.
uint32_t head(ObjectList list) { return list == ObjectList::foreground ? pool.foreground : pool.background; }

bool object_error(gsp_t *c, unsigned code)
{
    const auto caller = rd_long(c, c->r[SP]);
    const auto a1 = c->r[A1], a2 = c->r[A2];
    gsp_push(c, a1);
    gsp_push(c, a2);
    GSP_NZ(c, code);
    c->v = 0;
    if (!call(c, pool.error, {{A1, caller}, {A2, code}})) return false;
    c->r[A2] = gsp_pop(c);
    c->r[A1] = gsp_pop(c);
    return true;
}

uint32_t take_slot(gsp_t *c)
{
    const auto slot = rd_long(c, pool.free);
    if (slot) wr_long(c, pool.free, rd_long(c, slot));
    return slot;
}

int allocate_object(gsp_t *c)
{
    const auto slot = take_slot(c);
    c->r[A0] = slot;
    if (slot) {
        native::hit(allocated);
        c->r[A1] = 0;
        wr_long(c, slot + D::OPLINK, 0);
        wr_long(c, slot + D::ODATA_p, 0);
    } else {
        native::hit(exhausted);
        if (!object_error(c, 3)) return 1;
    }
    GSP_NZ(c, slot);
    c->v = 0;
    return returns(c);
}

void release_slot(gsp_t *c, uint32_t slot)
{
    wr_long(c, slot, rd_long(c, pool.free));
    // FREEOBJ's postincrement and SUBK leave flags visible to assembly callers.
    c->r[A0] = gsp_sub(c, slot + c->fs[1], 32, 0);
    wr_long(c, pool.free, c->r[A0]);
}
} // namespace

void bind_object_lists(const Symbols &s)
{
    pool = {s("OFREE"), s("OBJLST"), s("BAKLST"), s("ERRORLOG")};
}

void insert_object(gsp_t *c, ObjectList list)
{
    native::hit(list == ObjectList::foreground ? foreground : background);
    const auto slot = c->r[A0];
    const auto z = rd_word(c, slot + D::OZPOS), y = rd_word(c, slot + D::OYPOS);
    c->r[A1] = z;
    auto link = head(list);
    for (;;) {
        const auto next = rd_long(c, link);
        c->r[A14] = next;
        if (!next) {
            GSP_NZ(c, next);
            c->v = 0;
            break;
        }
        const auto next_z = rd_word(c, next + D::OZPOS);
        gsp_sub(c, z, next_z, 0);
        if (static_cast<int32_t>(z) < static_cast<int32_t>(next_z)) break;
        if (z == next_z) {
            const auto next_y = rd_word(c, next + D::OYPOS);
            gsp_sub(c, y, next_y, 0);
            if (static_cast<int32_t>(y) <= static_cast<int32_t>(next_y)) break;
        }
        link = next;
    }
    wr_long(c, slot, c->r[A14]);
    wr_long(c, link, slot);
}

bool delete_object(gsp_t *c, uint32_t slot, ObjectList list)
{
    c->r[A0] = slot;
    auto link = head(list);
    for (;;) {
        c->r[A1] = link;
        c->r[A14] = rd_long(c, link);
        if (!c->r[A14]) {
            native::hit(missing);
            return object_error(c, 1);
        }
        if (slot == c->r[A14]) break;
        gsp_sub(c, slot, c->r[A14], 0); // CALLERR preserves carry on a miss.
        link = c->r[A14];
    }
    native::hit(deleted);
    wr_long(c, link, rd_long(c, slot));
    c->r[A1] = 0;
    wr_word(c, slot + D::OXPOS, 0);
    release_slot(c, slot);
    return true;
}

bool register_object_lists(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("GETOBJ"), allocate_object}, {s("FREEOBJ"), [](gsp_t *c) {
            native::hit(freed); release_slot(c, c->r[A0]); return returns(c);
        }},
        {s("INSOBJ"), [](gsp_t *c) { insert_object(c, ObjectList::foreground); return returns(c); }},
        {s("INSBOBJ"), [](gsp_t *c) { insert_object(c, ObjectList::background); return returns(c); }},
        {s("DELOBJ"), [](gsp_t *c) { return delete_object(c, c->r[A0]) ? returns(c) : 1; }},
        {s("DELOBJA8"), [](gsp_t *c) { return delete_object(c, c->r[A8]) ? returns(c) : 1; }},
        {s("DELBOBJ"), [](gsp_t *c) { return delete_object(c, c->r[A0], ObjectList::background) ? returns(c) : 1; }}
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!gsp_native_register(address, 1, fn, "display object lists")) { error = "cannot register object lists"; return false; }
    return true;
}
} // namespace wwf::game

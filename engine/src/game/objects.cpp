// DISPLAY.ASM: the links in each object slot are also the links of the free list.
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
struct { uint32_t free, foreground, background, error, palette, world_x, world_y; } pool;
native::Probe allocated("GETOBJ: allocated"), exhausted("GETOBJ: none free"), freed("FREEOBJ: returned"),
    foreground("INSOBJ: an object in"), background("INSBOBJ: a background object in"),
    deleted("DELOBJ: an object deleted"), missing("DELOBJ: not on the list");

// Links are guest bit addresses so the original renderer and saved games see the same slots.
uint32_t head(ObjectList list) { return list == ObjectList::foreground ? pool.foreground : pool.background; }

bool object_error(gsp_t *c, unsigned code, unsigned saved = 0)
{
    const auto caller = rd_long(c, c->r[SP] + saved * 32);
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
    pool = {s("OFREE"), s("OBJLST"), s("BAKLST"), s("ERRORLOG"), s("pal_getf"), s("WORLDTLX"), s("WORLDTLY")};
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

namespace {
native::Probe mirrored_x("GANIOF: flipped H"), mirrored_y("GANIOF: flipped V"), bad_offset("GANIOF: bad offset"),
    image_palette("BEGINOBJ"), supplied_palette("BEGINOBJP"), no_sprite("BEGINOBJ(P): out of objects");

void animation_offset(gsp_t *c)
{
    auto offset = rd_long(c, c->r[A1] + eq::sys::IANIOFF);
    gsp_sub(c, offset, eq::sys::IROM, 0); // Without a flip, N and V survive the shift.
    if (!(c->n ^ c->v)) {
        native::hit(bad_offset);
        offset = 0;
    }
    c->r[A7] = offset & 0xffff0000u;
    c->r[A6] = gsp_sll(c, offset, 16);
    if (c->r[A4] & D::M_FLIPH) {
        native::hit(mirrored_x);
        c->r[A14] = (c->r[A2] - 1) << 16;
        c->r[A6] = gsp_add(c, 0u - c->r[A6], c->r[A14], 0);
    }
    c->z = !(c->r[A4] & D::M_FLIPV);
    if (!c->z) {
        native::hit(mirrored_y);
        c->r[A14] = ((c->r[A2] >> 16) - 1) << 16;
        c->r[A7] = gsp_add(c, 0u - c->r[A7], c->r[A14], 0);
    }
}

bool make_sprite(gsp_t *c, bool explicit_palette)
{
    auto &r = c->r;
    native::hit(explicit_palette ? supplied_palette : image_palette);
    for (int reg : {A2, A3, A4, A6, A7, A9, A10}) gsp_push(c, r[reg]);
    r[A9] = r[A0];
    r[A10] = r[A1];
    r[A0] = explicit_palette ? r[B0] : rd_long(c, r[A2] + eq::sys::ICMAP);
    GSP_NZ(c, r[A0]);
    c->v = 0;
    if (!call(c, pool.palette)) return false; // TODO(pal): call -> C++.
    const auto sprite = take_slot(c);
    r[A8] = sprite;
    if (sprite) {
        wr_long(c, sprite + D::OPAL, r[A0]);
        for (auto field : {D::ODATA_p, D::OXANI, D::OZVEL, D::ODOFF}) wr_long(c, sprite + field, 0);
        wr_word(c, sprite + D::OMISC, 0);
        wr_long(c, sprite + D::OSCALE, (256u << 16) | 256u);
        wr_word(c, sprite + D::OZPOS, r[A3]);
        wr_word(c, sprite + D::OID, r[A5]);
        wr_long(c, sprite + D::OXVEL, r[A6]);
        wr_long(c, sprite + D::OYVEL, r[A7]);
        r[A1] = r[A2];
        r[A2] = rd_long(c, r[A1]);
        animation_offset(c);
        wr_word(c, sprite + D::ODXOFF, rd_word(c, r[A1] + eq::sys::IANIOFFX));
        wr_word(c, sprite + D::ODYOFF, rd_word(c, r[A1] + eq::sys::IANIOFFY));
        wr_long(c, sprite + D::OXVAL, r[A9]);
        wr_long(c, sprite + D::OYVAL, r[A10]);
        wr_long(c, sprite + D::OIMG, r[A1]);
        wr_long(c, sprite + D::OSIZE, r[A2]);
        wr_long(c, sprite + D::OSAG, rd_long(c, r[A1] + eq::sys::ISAG));
        wr_word(c, sprite + D::OFLAGS, r[A4]);
        wr_long(c, sprite + D::OCTRL, (r[A4] & 0x803fu) | rd_word(c, r[A1] + eq::sys::ICTRL));
    } else {
        native::hit(no_sprite);
        if (!object_error(c, 3, 7)) return false;
        r[A8] = rd_long(c, pool.foreground); // begobjerr returns the existing first sprite.
        GSP_NZ(c, r[A8]);
        c->v = 0;
    }
    for (int reg : {A10, A9, A7, A6, A4, A3, A2}) r[reg] = gsp_pop(c);
    if (sprite) {
        wr_long(c, sprite + D::OPLINK, r[A13]);
        r[A0] = sprite;
        insert_object(c, ObjectList::foreground);
    }
    return true;
}

void world_coordinates(gsp_t *c)
{
    c->r[A8] = rd_long(c, pool.world_x);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A8], 0);
    if (!(c->r[A4] & D::M_3D)) {
        c->r[A8] = rd_long(c, pool.world_y);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A8], 0);
    }
}

template<bool (*Routine)(gsp_t *)>
int sprite_entry(gsp_t *c) { return Routine(c) ? returns(c) : 1; }
} // namespace

bool begin_object(gsp_t *c) { return make_sprite(c, false); }
bool begin_palette_object(gsp_t *c) { return make_sprite(c, true); }
bool begin_world_object(gsp_t *c) { world_coordinates(c); return begin_object(c); }
bool begin_world_palette_object(gsp_t *c) { world_coordinates(c); return begin_palette_object(c); }

bool register_object_lists(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("GANIOF"), [](gsp_t *c) { animation_offset(c); return returns(c); }},
        {s("BEGINOBJ"), sprite_entry<begin_object>}, {s("BEGINOBJP"), sprite_entry<begin_palette_object>},
        {s("BEGINOBJW"), sprite_entry<begin_world_object>}, {s("BEGINOBJWP"), sprite_entry<begin_world_palette_object>},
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

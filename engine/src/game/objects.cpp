// DISPLAY.ASM: the links in each object slot are also the links of the free list.
#include "game/palette.h"
#include "game/objects.h"
#include "game/mproc.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/state_access.h"

namespace wwf::game {

SceneObject *scene_object(gsp_t *c, uint32_t address) { return scene_object(*machine::machine_of(c), address); }

uint32_t next_object_slot(gsp_t *c, uint32_t link, unsigned width)
{
    if (width == 32) {
        if (const auto *slot = object_link(c, link)) return slot->get();
        return rd_long(c, link);
    }
    const auto value = read_raw(c, link, width);
    return c->fe[1] ? gsp_sext(value, width) : value;
}

void set_object_link(gsp_t *c, uint32_t link, uint32_t next, unsigned width)
{
    if (width == 32) {
        if (auto *slot = object_link(c, link)) {
            slot->set(next);
            return;
        }
    }
    write_raw(c, link, width, next);
}

namespace {
namespace D = eq::display;
struct { uint32_t free, foreground, background, error, world_x, world_y, after_table, after_world_table, ruby; } pool;
native::Probe applied("civani: set image"), invalid("civani: image below ROM");
native::Probe allocated("GETOBJ: allocated"), exhausted("GETOBJ: none free"), freed("FREEOBJ: returned"),
    foreground("INSOBJ: an object in"), background("INSBOBJ: a background object in"),
    deleted("DELOBJ: an object deleted"), missing("DELOBJ: not on the list");

uint32_t read_position(gsp_t *c, uint32_t slot, unsigned width, uint32_t offset, ObjectPosition SceneObject::*axis)
{
    if (!width) width = c->fs[0];
    const auto *object = scene_object(c, slot);
    const auto value = object && width == 16 ? (object->*axis).integer.get() : read_raw(c, slot + offset, width);
    return c->fe[0] ? gsp_sext(value, width) : value;
}

uint32_t head(ObjectList list) { return list == ObjectList::foreground ? pool.foreground : pool.background; }

uint32_t take_slot(gsp_t *c)
{
    const auto slot = next_object_slot(c, pool.free);
    if (slot) set_object_link(c, pool.free, next_object_slot(c, slot));
    return slot;
}

uint32_t release_slot(gsp_t *c, uint32_t slot)
{
    set_object_link(c, slot, next_object_slot(c, pool.free));
    // FREEOBJ's postincrement and SUBK leave flags visible to assembly callers.
    const auto released = gsp_sub(c, slot + c->fs[1], 32, 0);
    set_object_link(c, pool.free, released);
    return released;
}

void set_object_owner(gsp_t *c, uint32_t slot, uint32_t owner)
{
    if (auto *object = scene_object(c, slot)) object->owner.set(owner);
    else wr_long(c, slot + D::OPLINK, owner);
}
} // namespace

uint32_t object_y(gsp_t *c, uint32_t slot, unsigned width)
{
    return read_position(c, slot, width, D::OYPOS, &SceneObject::y);
}

uint32_t object_depth(gsp_t *c, uint32_t slot, unsigned width)
{
    return read_position(c, slot, width, D::OZPOS, &SceneObject::z);
}

bool allocate_sprite_slot(gsp_t *c)
{
    const auto slot = take_slot(c);
    c->r[A0] = slot;
    if (slot) {
        native::hit(allocated);
        c->r[A1] = 0;
        if (auto *object = scene_object(c, slot)) {
            object->owner.set(0);
            object->data.set(0);
        } else {
            wr_long(c, slot + D::OPLINK, 0);
            wr_long(c, slot + D::ODATA_p, 0);
        }
    } else {
        native::hit(exhausted);
        if (!report_error(c, pool.error, 3)) return false;
    }
    GSP_NZ(c, slot);
    c->v = 0;
    return true;
}

void bind_object_lists(const Symbols &s)
{
    bind_palette_allocation(s);
    pool = {s("OFREE"), s("OBJLST"), s("BAKLST"), s("ERRORLOG"), s("WORLDTLX"), s("WORLDTLY"),
            s("DISPLAY::BEGINOBJ_TBL.after_beginobj"), s("DISPLAY::BEGINOBJW_TBL.after_beginobjw"), s("RUBYPAL")};
}

void insert_object(gsp_t *c, ObjectList list)
{
    native::hit(list == ObjectList::foreground ? foreground : background);
    const auto slot = c->r[A0];
    const auto z = object_depth(c, slot), y = object_y(c, slot);
    c->r[A1] = z;
    auto link = head(list);
    for (;;) {
        const auto next = next_object_slot(c, link);
        c->r[A14] = next;
        if (!next) {
            GSP_NZ(c, next);
            c->v = 0;
            break;
        }
        const auto next_z = object_depth(c, next);
        gsp_sub(c, z, next_z, 0);
        if (static_cast<int32_t>(z) < static_cast<int32_t>(next_z)) break;
        if (z == next_z) {
            const auto next_y = object_y(c, next);
            gsp_sub(c, y, next_y, 0);
            if (static_cast<int32_t>(y) <= static_cast<int32_t>(next_y)) break;
        }
        link = next;
    }
    set_object_link(c, slot, c->r[A14]);
    set_object_link(c, link, slot);
}

namespace {
bool delete_object_from_list(gsp_t *c, uint32_t slot, ObjectList list, unsigned depth, uint32_t caller)
{
    c->r[A0] = slot;
    auto link = head(list);
    for (;;) {
        c->r[A1] = link;
        c->r[A14] = next_object_slot(c, link);
        if (!c->r[A14]) {
            native::hit(missing);
            if (!depth) return report_error(c, pool.error, 1);
            // CALLERR reads the return address for diagnostics when the object is absent.
            const auto sp = stack_pointer(c);
            set_stack_pointer(c, stack_pointer(c) - (depth - 1) * 32);
            push_word(c, caller);
            const bool ok = report_error(c, pool.error, 1);
            if (ok) set_stack_pointer(c, sp);
            return ok;
        }
        if (slot == c->r[A14]) break;
        gsp_sub(c, slot, c->r[A14], 0); // CALLERR preserves carry on a miss.
        link = c->r[A14];
    }
    native::hit(deleted);
    set_object_link(c, link, next_object_slot(c, slot));
    c->r[A1] = 0;
    if (auto *object = scene_object(c, slot)) object->x.integer.set(0);
    else wr_word(c, slot + D::OXPOS, 0);
    c->r[A0] = release_slot(c, slot);
    return true;
}
} // namespace

bool delete_object(gsp_t *c, uint32_t slot, ObjectList list)
{
    return delete_object_from_list(c, slot, list, 0, 0);
}

bool remove_foreground_object(gsp_t *c, uint32_t slot, unsigned depth, uint32_t caller)
{
    return delete_object_from_list(c, slot, ObjectList::foreground, depth, caller);
}

namespace {
native::Probe mirrored_x("GANIOF: flipped H"), mirrored_y("GANIOF: flipped V"), bad_offset("GANIOF: bad offset"),
    image_palette("BEGINOBJ"), supplied_palette("BEGINOBJP"), no_sprite("BEGINOBJ(P): out of objects");

void write_sprite_fields(gsp_t *c, uint32_t sprite, const SpriteStart &start, uint32_t palette, uint32_t size)
{
    if (auto *object = scene_object(c, sprite)) {
        object->palette.set(static_cast<uint16_t>(palette));
        object->color.set(static_cast<uint16_t>(palette >> 16));
        object->data.set(0);
        object->animation_x.set(0);
        object->velocity_z.set(0);
        object->draw_x_offset.set(0);
        object->draw_y_offset.set(0);
        object->misc.set(0);
        object->scale.set((256u << 16) | 256u);
        object->z.integer.set(static_cast<uint16_t>(start.depth));
        object->id.set(static_cast<uint16_t>(start.id));
        object->velocity_x.set(start.x_velocity);
        object->velocity_y.set(start.y_velocity);
        object->draw_x_offset.set(static_cast<uint16_t>(rd_word(c, start.image + eq::sys::IANIOFFX)));
        object->draw_y_offset.set(static_cast<uint16_t>(rd_word(c, start.image + eq::sys::IANIOFFY)));
        object->x.set(start.x);
        object->y.set(start.y);
        object->image.set(start.image);
        object->size.set(size);
        object->source.set(rd_long(c, start.image + eq::sys::ISAG));
        object->flags.set(static_cast<uint16_t>(start.flags));
        const auto control = (start.flags & 0x803fu) | rd_word(c, start.image + eq::sys::ICTRL);
        object->control.set(static_cast<uint16_t>(control));
        object->source_offset.set(static_cast<uint16_t>(control >> 16));
        return;
    }
    wr_long(c, sprite + D::OPAL, palette);
    for (auto field : {D::ODATA_p, D::OXANI, D::OZVEL, D::ODOFF}) wr_long(c, sprite + field, 0);
    wr_word(c, sprite + D::OMISC, 0);
    wr_long(c, sprite + D::OSCALE, (256u << 16) | 256u);
    wr_word(c, sprite + D::OZPOS, start.depth);
    wr_word(c, sprite + D::OID, start.id);
    wr_long(c, sprite + D::OXVEL, start.x_velocity);
    wr_long(c, sprite + D::OYVEL, start.y_velocity);
    wr_word(c, sprite + D::ODXOFF, rd_word(c, start.image + eq::sys::IANIOFFX));
    wr_word(c, sprite + D::ODYOFF, rd_word(c, start.image + eq::sys::IANIOFFY));
    wr_long(c, sprite + D::OXVAL, start.x);
    wr_long(c, sprite + D::OYVAL, start.y);
    wr_long(c, sprite + D::OIMG, start.image);
    wr_long(c, sprite + D::OSIZE, size);
    wr_long(c, sprite + D::OSAG, rd_long(c, start.image + eq::sys::ISAG));
    wr_word(c, sprite + D::OFLAGS, start.flags);
    wr_long(c, sprite + D::OCTRL, (start.flags & 0x803fu) | rd_word(c, start.image + eq::sys::ICTRL));
}

void animation_offset(gsp_t *c)
{
    auto offset = rd_long(c, c->r[A1] + eq::sys::IANIOFF);
    gsp_sub(c, offset, eq::sys::IROM, 0); // Without a flip, N and V survive the shift.
    if (static_cast<int32_t>(offset) >= static_cast<int32_t>(eq::sys::IROM)) {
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
    const bool mirror_y = (c->r[A4] & D::M_FLIPV) != 0;
    c->z = !mirror_y;
    if (mirror_y) {
        native::hit(mirrored_y);
        c->r[A14] = ((c->r[A2] >> 16) - 1) << 16;
        c->r[A7] = gsp_add(c, 0u - c->r[A7], c->r[A14], 0);
    }
}

bool make_sprite(gsp_t *c, bool explicit_palette)
{
    auto &r = c->r;
    native::hit(explicit_palette ? supplied_palette : image_palette);
    for (int reg : {A2, A3, A4, A6, A7, A9, A10}) push_word(c, r[reg]);
    r[A9] = r[A0];
    r[A10] = r[A1];
    r[A0] = explicit_palette ? r[B0] : rd_long(c, r[A2] + eq::sys::ICMAP);
    GSP_NZ(c, r[A0]);
    c->v = 0;
    const auto color = load_palette_color(c, r[A0]);
    const auto sprite = take_slot(c);
    r[A8] = sprite;
    if (sprite) {
        const SpriteStart start{r[A2], r[A4], r[A5], r[A9], r[A10], r[A3], r[A6], r[A7]};
        r[A1] = start.image;
        r[A2] = rd_long(c, r[A1]);
        animation_offset(c);
        write_sprite_fields(c, sprite, start, color, r[A2]);
    } else {
        native::hit(no_sprite);
        if (!report_error(c, pool.error, 3, 7)) return false;
        r[A8] = next_object_slot(c, pool.foreground); // begobjerr returns the existing first sprite.
        GSP_NZ(c, r[A8]);
        c->v = 0;
    }
    for (int reg : {A10, A9, A7, A6, A4, A3, A2}) r[reg] = pop_word(c);
    if (sprite) {
        set_object_owner(c, sprite, r[A13]);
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

namespace {
uint32_t place_foreground_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start, uint32_t palette)
{
    const auto sprite = take_slot(c);
    if (!sprite) {
        // The release diagnostic returns the existing first foreground sprite.
        native::hit(no_sprite);
        return next_object_slot(c, pool.foreground);
    }
    write_sprite_fields(c, sprite, start, palette, rd_long(c, start.image));
    set_object_owner(c, sprite, owner);

    native::hit(foreground);
    const auto depth = static_cast<int16_t>(object_depth(c, sprite, 16));
    const auto y = static_cast<int16_t>(object_y(c, sprite, 16));
    auto link = pool.foreground;
    while (const auto next = next_object_slot(c, link)) {
        const auto next_depth = static_cast<int16_t>(object_depth(c, next, 16));
        if (depth < next_depth || (depth == next_depth && y <= static_cast<int16_t>(object_y(c, next, 16))))
            break;
        link = next;
    }
    set_object_link(c, sprite, next_object_slot(c, link));
    set_object_link(c, link, sprite);
    return sprite;
}
}

uint32_t add_foreground_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start)
{
    native::hit(image_palette);
    const auto palette = allocate_foreground_palette(c, rd_long(c, start.image + eq::sys::ICMAP));
    return place_foreground_sprite(c, owner, start, palette);
}

namespace {
std::optional<uint32_t> recover_foreground_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start,
                                                  std::optional<uint32_t> palette, uint32_t caller, unsigned depth)
{
    // The original diagnostic can supply an existing foreground object after exhaustion.
    const ActorFrame actor(c, owner, 0);
    auto &r = c->r;
    if (palette) r[B0] = *palette;
    r[A0] = start.x;
    r[A1] = start.y;
    r[A2] = start.image;
    r[A3] = start.depth;
    r[A4] = start.flags;
    r[A5] = start.id;
    r[A6] = start.x_velocity;
    r[A7] = start.y_velocity;
    const auto stack = stack_pointer(c);
    set_stack_pointer(c, stack_pointer(c) - (depth - 1) * 32);
    push_word(c, caller);
    if (!(palette ? begin_palette_object(c) : begin_object(c))) return std::nullopt;
    set_stack_pointer(c, stack);
    return r[A8];
}
} // namespace

std::optional<uint32_t> create_foreground_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start,
                                                 uint32_t caller, unsigned depth)
{
    if (next_object_slot(c, pool.free)) return add_foreground_sprite(c, owner, start);
    return recover_foreground_sprite(c, owner, start, std::nullopt, caller, depth);
}

std::optional<uint32_t> add_palette_sprite(gsp_t *c, uint32_t owner, const SpriteStart &start, uint32_t palette,
                                           uint32_t caller, unsigned depth)
{
    if (next_object_slot(c, pool.free)) {
        native::hit(supplied_palette);
        return place_foreground_sprite(c, owner, start, allocate_foreground_palette(c, palette));
    }
    return recover_foreground_sprite(c, owner, start, palette, caller, depth);
}

namespace {
native::Probe table_sprite("BEGINOBJ_TBL: read row"), world_table_sprite("BEGINOBJW_TBL: read row"),
    group_match("obj_delc: removed ID"), group_skip("obj_delc: kept ID");

bool sprite_from_table(gsp_t *c, bool world)
{
    auto &r = c->r;
    const auto row = r[A0];
    native::hit(world ? world_table_sprite : table_sprite);
    for (int reg = A0; reg <= A7; ++reg) push_word(c, r[reg]);
    r[A0] = rd_word(c, row) << 16;
    r[A1] = gsp_sll(c, rd_word(c, row + 16), 16);
    r[A3] = rd_word(c, row + 32);
    r[A2] = rd_long(c, row + 48);
    r[A4] = rd_word(c, row + 80);
    r[A5] = rd_word(c, row + 96);
    r[A6] = rd_long(c, row + 112);
    r[A7] = rd_long(c, row + 144);
    r[A14] = row + 176;
    // CALLERR passes this return address to ERRORLOG when the pool is exhausted.
    push_word(c, world ? pool.after_world_table : pool.after_table);
    if (!(world ? begin_world_object(c) : begin_object(c))) return false;
    pop_word(c);
    for (int reg = A7; reg >= A0; --reg) r[reg] = pop_word(c);
    return true;
}

void delete_matching(gsp_t *c, uint32_t id, uint32_t ignore)
{
    // obj_delc leaves the caller's A2 and A3 in B0 and B1, even for an empty list.
    c->r[B0] = c->r[A2];
    c->r[B0 + 1] = c->r[A3];
    c->r[A0] = gsp_sext(id, c->fs[0]) & ~ignore;
    c->r[A1] = ignore;
    auto link = pool.foreground;
    while (const auto slot = next_object_slot(c, link)) {
        const auto candidate = rd_word(c, slot + D::OID) & ~ignore;
        if (gsp_sub(c, candidate, c->r[A0], 0)) {
            native::hit(group_skip);
            link = slot;
        } else {
            native::hit(group_match);
            const auto next = next_object_slot(c, slot);
            set_object_link(c, link, next);
            release_slot(c, slot);
        }
    }
    c->r[A14] = 0;
    GSP_NZ(c, c->r[A2]);
    c->v = 0;
}
} // namespace

bool begin_table_object(gsp_t *c) { return sprite_from_table(c, false); }
void delete_objects_by_id(gsp_t *c, uint32_t id) { delete_matching(c, id, 0); }

namespace {
native::Probe stopped("score tables: stop motion"), scrolling("score tables: scroll row"),
              fixed("score tables: keep fixed object"), clipped("score tables: delete off top");

uint32_t next_score_sprite(gsp_t *c, uint32_t object)
{
    c->r[A8] = next_object_slot(c, object);
    GSP_NZ(c, c->r[A8]);
    c->v = 0;
    return c->r[A8];
}
} // namespace

// HSTD.ASM scrolls the foreground list, including the letters created by the text renderer.
void stop_score_objects(gsp_t *c)
{
    c->r[A1] = 0;
    for (auto slot = next_score_sprite(c, pool.foreground); slot; slot = next_score_sprite(c, slot)) {
        native::hit(stopped);
        wr_long(c, slot + D::OYVEL, 0);
    }
}

bool scroll_score_objects(gsp_t *c)
{
    c->r[A8] = pool.foreground;
    GSP_NZ(c, pool.ruby);
    c->v = 0;
    const auto ruby = load_palette_color(c, pool.ruby);
    c->r[A1] = 0xfffe0000u; // two pixels upward per tick
    for (auto slot = next_score_sprite(c, c->r[A8]); slot; slot = next_score_sprite(c, slot)) {
        c->r[A2] = rd_word(c, slot + D::OPAL);
        gsp_sub(c, ruby, c->r[A2], 0);
        if (ruby == c->r[A2]) {
            native::hit(fixed);
            continue;
        }
        c->r[A2] = object_depth(c, slot);
        gsp_sub(c, c->r[A2], 0x1798, 0);
        if (static_cast<int32_t>(c->r[A2]) > 0x1798) {
            native::hit(fixed);
            continue;
        }
        native::hit(scrolling);
        wr_long(c, slot + D::OYVEL, c->r[A1]);
    }
    return true;
}

bool clip_score_objects(gsp_t *c)
{
    c->r[A3] = 0xffe20000u; // -30 in 16.16 coordinates
    auto slot = next_score_sprite(c, pool.foreground);
    while (slot) {
        c->r[A2] = rd_long(c, slot + D::OYVAL);
        gsp_sub(c, c->r[A2], c->r[A3], 0);
        if (static_cast<int32_t>(c->r[A2]) <= static_cast<int32_t>(c->r[A3])) {
            native::hit(clipped);
            c->r[A9] = next_object_slot(c, slot);
            {
                Frame frame(c);
                if (!delete_object(c, slot)) return false;
            }
            // DELOBJA8 linked the freed slot into OFREE. Use its previously saved successor.
            slot = c->r[A8] = c->r[A9];
            GSP_NZ(c, slot);
            c->v = 0;
        } else {
            slot = next_score_sprite(c, slot);
        }
    }
    return true;
}

// UTIL.ASM civani takes the six low control bits from A1. civanic retains the object's current low bits.
bool set_sprite_image(gsp_t *c)
{
    const auto object = c->r[A8], image = c->r[A0];
    gsp_sub(c, image, eq::sys::ROM, 0);
    if (image < eq::sys::ROM) {
        native::hit(invalid);
        return report_error(c, pool.error, 2, 2);
    }
    native::hit(applied);
    if (auto *sprite = scene_object(c, object); sprite && c->fs[0] == 16 && c->fs[1] == 32) {
        sprite->draw_x_offset.set(static_cast<uint16_t>(rd_word(c, image + eq::sys::IANIOFFX)));
        sprite->draw_y_offset.set(static_cast<uint16_t>(rd_word(c, image + eq::sys::IANIOFFY)));
        sprite->image.set(image);
        sprite->size.set(rd_long(c, image));
        sprite->source.set(rd_long(c, image + eq::sys::ISAG));
        const auto control = (sprite->control.get() & ~0x0fbfu) | (c->r[A1] & 0x3f) |
            (read_raw(c, image + eq::sys::ICTRL + 7, 5) << 7);
        sprite->control.set(static_cast<uint16_t>(control));
    } else {
        store_field(c, object + D::ODXOFF, 0, rd_word(c, image + eq::sys::IANIOFFX));
        store_field(c, object + D::ODYOFF, 0, rd_word(c, image + eq::sys::IANIOFFY));
        store_field(c, object + D::OIMG, 1, image);
        store_field(c, object + D::OSIZE, 1, load_field(c, image, 1));
        store_field(c, object + D::OSAG, 1, load_field(c, image + eq::sys::ISAG, 1));
        write_raw(c, object + D::OCTRL + 7, 5, read_raw(c, image + eq::sys::ICTRL + 7, 5));
        write_raw(c, object + D::OCTRL, 6, c->r[A1]);
    }
    c->fs[0] = 16; c->fe[0] = 1;
    return true;
}

bool replace_sprite_image(gsp_t *c)
{
    c->r[A1] = rd_word(c, c->r[A8] + D::OCTRL);
    return set_sprite_image(c);
}

void image_offset(gsp_t *c)
{
    animation_offset(c);
}

bool register_object_lists(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("STOP_ALL_OBJS"), [](gsp_t *c) { stop_score_objects(c); return returns(c); }},
        {s("MOVE_ALL_OBJS_UP"), sprite_entry<scroll_score_objects>},
        {s("DELETE_ANY_OFF_TOP"), sprite_entry<clip_score_objects>},
        {s("BEGINOBJ_TBL"), sprite_entry<begin_table_object>},
        {s("BEGINOBJW_TBL"), [](gsp_t *c) { return sprite_from_table(c, true) ? returns(c) : 1; }},
        {s("obj_del1c"), [](gsp_t *c) { delete_objects_by_id(c, c->r[A0]); return returns(c); }},
        {s("obj_delc"), [](gsp_t *c) { delete_matching(c, c->r[A0], c->r[A1]); return returns(c); }},
        {s("civanic"), sprite_entry<replace_sprite_image>}, {s("civani"), sprite_entry<set_sprite_image>},
        {s("GANIOF"), [](gsp_t *c) { animation_offset(c); return returns(c); }},
        {s("BEGINOBJ"), sprite_entry<begin_object>}, {s("BEGINOBJP"), sprite_entry<begin_palette_object>},
        {s("BEGINOBJW"), sprite_entry<begin_world_object>}, {s("BEGINOBJWP"), sprite_entry<begin_world_palette_object>},
        {s("GETOBJ"), sprite_entry<allocate_sprite_slot>}, {s("FREEOBJ"), [](gsp_t *c) {
            native::hit(freed); c->r[A0] = release_slot(c, c->r[A0]); return returns(c);
        }},
        {s("INSOBJ"), [](gsp_t *c) { insert_object(c, ObjectList::foreground); return returns(c); }},
        {s("INSBOBJ"), [](gsp_t *c) { insert_object(c, ObjectList::background); return returns(c); }},
        {s("DELOBJ"), [](gsp_t *c) { return delete_object(c, c->r[A0]) ? returns(c) : 1; }},
        {s("DELOBJA8"), [](gsp_t *c) { return delete_object(c, c->r[A8]) ? returns(c) : 1; }},
        {s("DELBOBJ"), [](gsp_t *c) { return delete_object(c, c->r[A0], ObjectList::background) ? returns(c) : 1; }}
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!register_native(address, 1, fn, "display object lists")) { error = "cannot register object lists"; return false; }
    return true;
}
} // namespace wwf::game

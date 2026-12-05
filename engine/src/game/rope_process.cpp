// ROPES.ASM: one scheduled task per bank, with four independently animated tracks.
#include "game/rope_task.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace rope_task {
native::Probe built("rope: bank created"), discarded("rope: reduced horizontal bank"), ticking("ropes #main_loop: a tick"),
    ordered("new_command_wake"), accepted("new_command_wake: a rope's new script"), lower("rope: lower priority"),
    absent("rope: no shadow");
}
namespace {
namespace R = eq::ropes_asm;
namespace P = eq::mproc;
using namespace rope_task;
struct {
    uint32_t master, first_side, front, reduce, update, after_update, sleep, die;
    uint32_t create, created, order, tick;
} bank;
native::Probe direct_bank("rope bank: resumed from task data");
constexpr unsigned shadow_track = 3;
constexpr unsigned track_count = shadow_track + 1;

uint32_t rope_track(uint32_t slot, unsigned segment)
{
    return slot + R::PDBLKSTART + segment * R::PDBLKSIZ;
}

void clear_rope_track(gsp_t *c, uint32_t track)
{
    for (auto offset : {R::PD_OBJ2, R::PD_SCPTR, R::PD_SQPTR}) wr_long(c, track + offset, 0);
    for (auto offset : {R::PD_SCCNT, R::PD_SQCNT, R::PD_PRIORITY}) wr_word(c, track + offset, 0);
}

ProcessLocals create_bank(gsp_t *c, uint32_t slot, uint32_t group)
{
    const auto master_entry = bank.master + group * 32;
    wr_long(c, slot + P::PDATA, 0);
    const auto shadow = rope_track(slot, shadow_track);
    wr_long(c, shadow, 0);
    clear_rope_track(c, shadow);

    auto cursor = rd_long(c, master_entry);
    uint32_t sprite = 0;
    unsigned segment = 0;
    for (bool second_half : {false, true}) {
        for (segment = 0;; ++segment) {
            const auto image = rd_long(c, cursor);
            cursor += 32;
            if (!image) break;
            const auto flags = read_raw(c, cursor, 16) | eq::sys::DMAWNZ | eq::display::M_3D;
            const auto id = read_raw(c, cursor + 16, 16);
            const auto x = (read_raw(c, cursor + 32, 16) + 104) << 16;
            const auto y = (read_raw(c, cursor + 48, 16) - 258) << 16;
            const auto z = read_raw(c, cursor + 64, 16);
            cursor += 80;
            sprite = add_foreground_sprite(c, slot, {image, flags, id, x, y, z, 0, 0});
            const auto track = rope_track(slot, segment);
            if (second_half) {
                wr_long(c, track + R::PD_OBJ2, sprite);
            } else {
                wr_long(c, track, sprite);
                clear_rope_track(c, track);
                sprite = 0;
            }
        }
    }
    native::hit(built);
    return {sprite, rope_track(slot, segment), cursor, master_entry};
}

void install_priority_scripts(gsp_t *c, uint32_t slot)
{
    native::hit(ordered);
    auto orders = rd_long(c, slot + P::PDATA);
    for (unsigned index = 0; index < track_count; ++index, orders += 48) {
        const auto track = rope_track(slot, index);
        if (index == shadow_track && !rd_long(c, track)) {
            native::hit(absent);
            break;
        }
        const auto next = static_cast<int16_t>(read_raw(c, orders, 16));
        const auto current = static_cast<int16_t>(read_raw(c, track + R::PD_PRIORITY, 16));
        if (current > next) { native::hit(lower); continue; }
        native::hit(accepted);
        const auto script = rd_long(c, orders + 16);
        wr_word(c, track + R::PD_PRIORITY, next);
        wr_long(c, track + R::PD_SCPTR, script);
        wr_word(c, track + R::PD_SCCNT, read_raw(c, script, 16));
        wr_long(c, track + R::PD_SQPTR, rd_long(c, script + 16));
        wr_word(c, track + R::PD_SQCNT, 1);
    }
}

template<RopeWake Wake>
int entry(gsp_t *c) { return run_rope_task(c, Wake); }
}

int run_rope_task(gsp_t *c, RopeWake phase)
{
    const auto slot = Process(c).base;
    auto [locals, scheduled] = resume_process_locals(c);
    if (scheduled) native::hit(direct_bank);
    switch (phase) {
    case RopeWake::create:
        publish_process_locals(c, create_bank(c, slot, locals.a11));
        return sleep(c, bank.sleep, 2, bank.created);
    case RopeWake::created:
        if (read_raw(c, bank.reduce, 16) && locals.a11 < bank.first_side) {
            native::hit(discarded);
            wr_long(c, bank.front, 0);
            wr_long(c, bank.front + 32, 0);
            return die(c, bank.die);
        }
        locals.a9 = bank.update;
        break;
    case RopeWake::order:
        install_priority_scripts(c, slot);
        break;
    case RopeWake::tick:
        // The saved callback has a single producer: the initial wake above.
        if (locals.a9 != bank.update) return 0;
        native::hit(ticking);
        for (unsigned index = 0; index < track_count; ++index)
            locals.a8 = tick_rope_track(c, rope_track(slot, index), locals.a8);
        locals.a10 = bank.after_update;
        break;
    }
    publish_process_locals(c, locals);
    return sleep(c, bank.sleep, 1, bank.tick);
}

void bind_rope_task(const Symbols &s)
{
    bind_object_lists(s);
    bank = {s("__blk1#master_table"), s("__blk1#siderope_start"), s("front_rproc"), s("reduce_bog"),
            s("rope_update"), s("ROPES::__blk1#tightloop.after_a10"), s("PRCSLP"), s("SUCIDE"),
            s("rope"), s("ROPES::__blk1.create_done.wake"), s("new_command_wake"), s("ROPES::__blk1.main_loop.wake")};
}

bool register_direct_rope_process(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_rope_task(s);
    if (!error.empty()) return false;
    if (!register_native_entry(bank.create, entry<RopeWake::create>, "rope") ||
        !register_native_entry(bank.created, entry<RopeWake::created>, "rope: creation wake") ||
        !register_native_entry(bank.order, entry<RopeWake::order>, "new_command_wake") ||
        !register_native_entry(bank.tick, entry<RopeWake::tick>, "rope: tick")) {
        error = "cannot register rope bank process";
        return false;
    }
    return true;
}
} // namespace wwf::game

// ANIM.ASM: a trail emits one short-lived sprite for each piece of the wrestler's current image.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace I = eq::sys;
struct { uint32_t piece, emit_wake, create_wake, end_wake, sleep, die; } shadow;
constexpr uint32_t rate_field = 32, lifespan_field = 48; // Palette pointer, interval, lifespan
native::Probe emit("shadow trail: emit"), extra("shadow trail: multipart image"), off("shadow trail: stopped"),
              capture("shadow piece: capture"), show("shadow piece: display"), expire("shadow piece: expire");

int emit_image(gsp_t *c)
{
    c->r[A0] = rd_long(c, c->r[A11] + P::SHADTRAIL_PROC);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (!c->r[A0]) {
        native::hit(off);
        return die(c, shadow.die);
    }
    native::hit(emit);
    c->r[A10] = fighter_track(c, c->r[A11], FighterTrack::main).read(TrackLong::frame);
    if (!create(c, 0, shadow.piece)) return 1;
    c->r[A9] = rd_word(c, c->r[A10] + I::IPCOUNT);
    c->r[A10] += I::IANI2Y;
    while ((c->r[A9] = gsp_sub(c, c->r[A9], 1, 0)) != 0) {
        native::hit(extra);
        c->r[A10] += I::ICBZ - I::IANI2Y;
        if (!create(c, 0, shadow.piece)) return 1;
    }
    c->r[A0] = rd_word(c, c->r[A8] + rate_field);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    return sleep(c, shadow.sleep, c->r[A0], shadow.emit_wake);
}

int capture_piece(gsp_t *c)
{
    native::hit(capture);
    const auto owner = c->r[A11];
    c->r[A9] = rd_word(c, c->r[A8] + lifespan_field);
    c->r[A0] = eq::ring::Y_SCALE_MULTIPLIER;
    c->r[A1] = rd_word(c, owner + P::OBJ_ZPOSINT);
    c->r[A1] = low_product(c, c->r[A1], c->r[A0]);
    c->r[A1] = gsp_sub(c, c->r[A1], rd_word(c, owner + P::OBJ_YPOSINT) << 16, 0);
    c->r[A0] = rd_long(c, owner + P::OBJ_XPOS);
    c->r[A2] = c->r[A10];
    c->r[A3] = gsp_srl(c, rd_long(c, owner + P::OBJ_PRIORITY), 16);
    c->r[A4] = rd_word(c, owner + P::OBJ_CONTROL);
    // PUSHP preserves the captured position and image for the next tick.
    for (int reg = A0; reg <= A4; ++reg) {
        c->r[A12] -= 32;
        wr_long(c, c->r[A12], c->r[reg]);
    }
    GSP_NZ(c, 1); // SLEEP 1 uses MOVI.
    c->v = 0;
    return sleep(c, shadow.sleep, 1, shadow.create_wake);
}

int display_piece(gsp_t *c)
{
    native::hit(show);
    for (int reg = A4; reg >= A0; --reg) {
        c->r[reg] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
    c->r[B0] = rd_long(c, c->r[A8]); // BEGINOBJP takes its palette in B0.
    GSP_NZ(c, c->r[B0]);
    c->v = 0;
    c->z = 1; // CLR A5,A6,A7
    if (!call_cpp<begin_palette_object>(c, {{A5, 0}, {A6, 0}, {A7, 0}})) return 1;
    GSP_NZ(c, c->r[A9]);
    c->v = 0;
    return sleep(c, shadow.sleep, c->r[A9], shadow.end_wake);
}

int expire_piece(gsp_t *c)
{
    native::hit(expire);
    {
        Frame frame(c);
        if (!delete_object(c, c->r[A8])) return 1;
    }
    return die(c, shadow.die);
}
} // namespace

bool register_shadow_trail(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_lists(s);
    bind_object_lists(s);
    shadow = {s("shadow_proc"), s("ANIM::__blk418.done.wake"), s("ANIM::shadow_proc.wake1"),
              s("ANIM::shadow_proc.wake2"), s("PRCSLP"), s("SUCIDE")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("shadow_gen"), emit_image}, {shadow.emit_wake, emit_image}, {shadow.piece, capture_piece},
        {shadow.create_wake, display_piece}, {shadow.end_wake, expire_piece}
    };
    if (!error.empty()) return false;
    for (auto [addr, fn] : entries) if (!register_native_entry(addr, fn, "ANIM: shadow trail")) {
        error = "cannot register shadow trail";
        return false;
    }
    return true;
}
} // namespace wwf::game

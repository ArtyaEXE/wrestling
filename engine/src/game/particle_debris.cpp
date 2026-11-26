// SPECIAL.ASM: the reaction process selects debris art, sound and emission timing.
#include "game/mproc.h"
#include "game/particles.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace W = eq::plyr;
namespace db {
// Bit offsets of the debris descriptor in SPECIAL.ASM.
constexpr uint32_t loops = 0, per_batch = 16, pause = 32;
}
struct {
    uint32_t count, chance, sound, sound_table, presets, art, taker_pin, child, wake, sleeper, end;
} debris;
native::Probe rejected("react_debris: chance rejected"), crowded("react_debris: at capacity"),
              batch("react_debris: emitted a batch"), bat("react_debris: pin bats");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

bool emit_fragment(gsp_t *c)
{
    const auto parent = c->r[A13], wrestler = c->r[A11];
    gsp_push(c, c->r[A0]);
    auto index = 32 * particle_random(c, 7);
    const auto character = rd_word(c, wrestler + W::WRESTLERNUM);
    c->r[A14] = character;
    if (character == 2) {
        c->r[A1] = rd_long(c, wrestler + W::ANIBASE);
        if (c->r[A1] == debris.taker_pin) {
            native::hit(bat);
            for (auto reg : {A1,A2,A3,A4,A5,A6,A7,A8,A9,A10,A14}) gsp_push(c, c->r[reg]);
            if (!call(c, debris.sound, {{A0, 0xcf}})) return false;
            for (auto reg : {A14,A10,A9,A8,A7,A6,A5,A4,A3,A2,A1}) c->r[reg] = gsp_pop(c);
            index = 8 * 32;
        }
    }
    c->r[A14] = rd_long(c, debris.art + 32 * character);
    c->r[A0] = gsp_add(c, c->r[A14], index, 0);
    wr_long(c, parent + eq::mproc::PDATA, rd_long(c, c->r[A0]));
    if (!create(c, eq::game::DEBRIS_PID, debris.child)) return false;
    wr_long(c, c->r[A0] + P::SP_ANIMPTR, rd_long(c, parent + eq::mproc::PDATA));
    c->r[A0] = observed(c, gsp_pop(c));
    return true;
}

int finish_emitter(gsp_t *c)
{
    c->r[A14] = gsp_sub(c, rd_word(c, debris.count), 1, 0);
    wr_word(c, debris.count, c->r[A14]);
    return die(c, debris.end);
}

int emit_batches(gsp_t *c)
{
    do {
        native::hit(batch);
        c->r[A0] = rd_word(c, c->r[A10] + db::per_batch);
        do {
            if (!emit_fragment(c)) return 1;
        } while (--c->r[A0]);
        const auto delay = observed(c, rd_word(c, c->r[A10] + db::pause));
        if (delay) return sleep(c, debris.sleeper, delay, debris.wake);
    } while (--c->r[A9]);
    return finish_emitter(c);
}

int start_debris(gsp_t *c)
{
    c->r[A0] = observed(c, rd_word(c, c->r[A8]));
    if (!call(c, debris.chance)) return 1; // TODO(util): direct RNDPER.
    if (c->c || c->z) {
        native::hit(rejected);
        return die(c, debris.end);
    }
    c->r[A14] = rd_word(c, debris.count);
    gsp_sub(c, c->r[A14], eq::game::DEBRIS_MAX, 0);
    if (!(c->n ^ c->v)) {
        native::hit(crowded);
        return die(c, debris.end);
    }
    wr_word(c, debris.count, c->r[A14] + 1);
    const auto character = rd_word(c, c->r[A11] + W::WRESTLERNUM);
    c->r[A10] = rd_long(c, debris.sound_table + 32 * character);
    c->r[A0] = observed(c, rd_word(c, c->r[A10]));
    c->r[A10] += 16;
    if (c->r[A0]) {
        c->r[A10] += particle_random(c, c->r[A0]) * 16;
        c->r[A0] = observed(c, rd_word(c, c->r[A10]));
        if (c->r[A0] && !call(c, debris.sound)) return 1;
    }
    c->r[A10] = rd_long(c, debris.presets + 32 * rd_word(c, c->r[A8] + 16));
    c->r[A8] += 32;
    c->r[A9] = rd_word(c, c->r[A10] + db::loops);
    return emit_batches(c);
}

int resume_debris(gsp_t *c) { return --c->r[A9] ? emit_batches(c) : finish_emitter(c); }
} // namespace

bool register_particle_debris(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_lists(s);
    bind_random(s);
    debris = {s("debris_count"), s("RNDPER"), s("triple_sound"), s("WHICH_DEBRIS_SOUND"), s("__blk1089#debris_table"),
              s("debris_anims"), s("und_4_pin2_anim"), s("react_debris2"), s("__blk1089#skp"), s("PRCSLP"), s("SUCIDE")};
    const auto start = s("react_debris");
    if (!error.empty()) return false;
    if (!gsp_native_register(start, 1, start_debris, "react_debris") ||
        !gsp_native_register(debris.wake, 1, resume_debris, "react_debris wake")) {
        error = "cannot register debris emitter";
        return false;
    }
    return true;
}
} // namespace wwf::game

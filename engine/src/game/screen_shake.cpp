// Camera shakes add a decaying vertical offset and remove it before the next sample.
#include "game/integer_math.h"
#include "game/screen_shake.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace shake_state {
Addresses shake;
native::Probe ignored("SHAKER2: nonpositive duration"), replaced("SHAKER2: replace active shake"),
    applied("shaker: apply offset"), wrapped("shaker: restart wave"), finished("shaker: clear offset"),
    direct_request("screen shake: spawned directly"), direct_tick("screen shake: resumed from task data");
}

namespace {
using namespace shake_state;

uint32_t signed_sample(gsp_t *c, uint32_t address)
{
    return uint32_t(static_cast<int16_t>(read_raw(c, address, 16)));
}

bool spawn_shake(gsp_t *c, uint32_t parent, uint32_t duration, ProcessLocals locals)
{
    if (read_raw(c, shake.active, 16)) {
        native::hit(replaced);
        remove_processes_by_id(c, parent, eq::game::SHAKE_PID);
        const auto previous = signed_sample(c, shake.offset);
        wr_long(c, shake.world_y, rd_long(c, shake.world_y) - previous);
    }
    wr_word(c, shake.active, 1);
    locals.a10 = duration;
    if (spawn_process(c, parent, eq::game::SHAKE_PID, shake.child, locals)) {
        native::hit(direct_request);
        return true;
    }
    return create_child_with_diagnostics(c, parent, eq::game::SHAKE_PID, shake.child, locals, 0).has_value();
}
}

bool try_start_screen_shake(gsp_t *c, uint32_t parent, uint32_t duration, const ProcessLocals &locals)
{
    if (static_cast<int32_t>(duration) <= 0) {
        native::hit(ignored);
        return true;
    }
    if (!can_spawn_processes(c, shake.child, 1)) return false;
    return spawn_shake(c, parent, duration, locals);
}

bool spawn_screen_shake(gsp_t *c, uint32_t parent, uint32_t duration, const ProcessLocals &locals)
{
    if (static_cast<int32_t>(duration) <= 0) {
        native::hit(ignored);
        return true;
    }
    return spawn_shake(c, parent, duration, locals);
}

std::optional<ProcessLocals> tick_screen_shake(gsp_t *c, bool starting, ProcessLocals locals)
{
    native::hit(direct_tick);
    auto world = rd_long(c, shake.world_y);
    if (starting) {
        locals.a9 = last_sample;
        locals.a11 = locals.a10;
    } else {
        world -= rd_long(c, shake.offset);
        if (!--locals.a10) {
            native::hit(finished);
            wr_long(c, shake.world_y, world);
            wr_word(c, shake.active, 0);
            wr_word(c, shake.offset, 0);
            return std::nullopt;
        }
    }
    native::hit(applied);
    const auto scale = unsigned_quotient(locals.a10 << 6, locals.a11).value;
    const auto sine = signed_sample(c, shake.sine + 16 * locals.a9);
    const auto attenuation = signed_sample(c, shake.decay + 16 * (64 - scale));
    const auto offset = (static_cast<int32_t>(sine * attenuation) >> 5) * locals.a11;
    if (--locals.a9 == 0) {
        native::hit(wrapped);
        locals.a9 = last_sample;
    }
    wr_long(c, shake.offset, offset);
    wr_long(c, shake.world_y, world + offset);
    return locals;
}

void bind_screen_shake(const Symbols &s)
{
    bind_process_lists(s);
    shake = {s("__blk111#SHK_ON"), s("__blk111#Y_ADJ"), s("WORLDTLY"), s("__blk111#sine_table"),
             s("__blk111#exp_table"), s("__blk111#shaker"), s("UTIL::__blk111.table_ok.wake"), s("PRCSLP"), s("SUCIDE")};
}
} // namespace wwf::game

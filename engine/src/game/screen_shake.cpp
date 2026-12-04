// UTIL.ASM SHAKER2. A child applies one vertical offset per tick and removes it on waking.
#include "game/integer_math.h"
#include "game/screen_shake.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t active, offset, world_y, sine, decay, child, wake, sleep, die; } shake;
constexpr uint32_t last_sample = 9;
native::Probe ignored("SHAKER2: nonpositive duration"), replaced("SHAKER2: replace active shake"),
              applied("shaker: apply offset"), wrapped("shaker: restart wave"), finished("shaker: clear offset"),
              direct_request("screen shake: spawned directly"), direct_tick("screen shake: resumed from task data");

struct ShakeWave { uint32_t sample, remaining, duration; };

uint32_t wave_offset(gsp_t *c, ShakeWave &wave)
{
    native::hit(applied);
    const auto sine = rd_word(c, shake.sine + 16 * wave.sample);
    const auto fraction = unsigned_quotient(wave.remaining << 6, wave.duration).value;
    const auto attenuation = rd_word(c, shake.decay + 16 * (64 - fraction));
    const auto product = gsp_sext(sine,c->fs[1])*attenuation;
    const auto offset = (static_cast<int32_t>(product) >> 5) * gsp_zext(wave.duration, c->fs[1]);
    if (--wave.sample == 0) {
        native::hit(wrapped);
        wave.sample = last_sample;
    }
    return offset;
}

int advance_wave(gsp_t *c, bool starting)
{
    auto &r = c->r;
    const bool direct = c->running_slice == GSP_DIRECT_TASK && owns_process_frame(c);
    const auto saved = direct ? load_process_locals(c, r[A13]) : ProcessLocals{r[A8], r[A9], r[A10], r[A11]};
    ShakeWave wave{saved.a9, saved.a10, saved.a11};
    if (direct) native::hit(direct_tick);
    if (starting) {
        wave.sample = last_sample;
        wave.duration = wave.remaining;
    } else {
        const auto previous_offset = rd_long(c, shake.offset);
        const auto world = rd_long(c, shake.world_y);
        if (direct) wr_long(c, shake.world_y, world - previous_offset);
        else {
            r[A14] = previous_offset;
            r[A1] = gsp_sub(c, world, previous_offset, 0);
            wr_long(c, shake.world_y, r[A1]);
        }
        if (!--wave.remaining) {
            native::hit(finished);
            if (!direct) {
                r[A10] = 0;
                r[A14] = 0;
                c->z = 1;
            }
            wr_word(c, shake.active, 0);
            wr_word(c, shake.offset, 0);
            return die(c, shake.die);
        }
    }

    const auto offset = wave_offset(c, wave);
    wr_long(c, shake.offset, offset);
    const auto world = rd_long(c, shake.world_y);
    if (direct) wr_long(c, shake.world_y, world + offset);
    else {
        r[A14] = world;
        r[A1] = gsp_add(c, offset, world, 0);
        wr_long(c, shake.world_y, r[A1]);
    }
    publish_process_locals(c, {saved.a8, wave.sample, wave.remaining, wave.duration});
    return sleep(c, shake.sleep, 1, shake.wake);
}

int begin_wave(gsp_t *c) { return advance_wave(c, true); }
int wake(gsp_t *c) { return advance_wave(c, false); }
}

bool start_screen_shake(gsp_t *c)
{
    auto &r = c->r;
    if (static_cast<int32_t>(r[A10]) <= 0) {
        set_result_flags(c,r[A10]);
        native::hit(ignored);
        return true;
    }
    r[A0] = rd_word(c,shake.active);
    if (r[A0]) {
        native::hit(replaced);
        if (!call_cpp<remove_process_class>(c,{{A0,eq::game::SHAKE_PID}})) return false;
        // The replacement path reads the previous adjustment as a signed word.
        r[A14] = rd_word(c,shake.offset);
        r[A0] = gsp_sub(c,rd_long(c,shake.world_y),r[A14],0);
        wr_long(c,shake.world_y,r[A0]);
    }
    r[A14] = 1;
    wr_word(c,shake.active,1);
    return create(c,eq::game::SHAKE_PID,shake.child);
}

bool try_start_screen_shake(gsp_t *c, uint32_t parent, uint32_t duration, const ProcessLocals &inherited)
{
    if (static_cast<int32_t>(duration) <= 0) {
        native::hit(ignored);
        return true;
    }
    // The registered entry retains the diagnostic path, including a class removal when FREE is empty.
    if (!can_spawn_processes(c, shake.child, 1)) return false;
    if (rd_word(c, shake.active)) {
        native::hit(replaced);
        remove_processes_by_id(c, parent, eq::game::SHAKE_PID);
        const auto previous = rd_word(c, shake.offset);
        wr_long(c, shake.world_y, rd_long(c, shake.world_y) - previous);
    }
    wr_word(c, shake.active, 1);
    const auto child = spawn_process(c, parent, eq::game::SHAKE_PID, shake.child,
                                     {inherited.a8, inherited.a9, duration, inherited.a11});
    if (child) native::hit(direct_request);
    return child.has_value();
}

void bind_screen_shake(const Symbols &s)
{
    bind_process_lists(s);
    shake = {s("__blk111#SHK_ON"),s("__blk111#Y_ADJ"),s("WORLDTLY"),s("__blk111#sine_table"),
             s("__blk111#exp_table"),s("__blk111#shaker"),s("UTIL::__blk111.table_ok.wake"),s("PRCSLP"),s("SUCIDE")};
}

bool register_screen_shake(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_screen_shake(s);
    const auto entry=s("SHAKER2");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(entry,[](gsp_t *c){ return start_screen_shake(c) ? returns(c) : 1; },"SHAKER2") ||
        !gsp_native_register_entry(shake.child,begin_wave,"shaker") || !gsp_native_register_entry(shake.wake,wake,"shaker: wake")) {
        error="cannot register screen shake";
        return false;
    }
    return true;
}
}

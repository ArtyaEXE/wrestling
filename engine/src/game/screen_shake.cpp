// UTIL.ASM SHAKER2. A child applies one vertical offset per tick and removes it on waking.
#include "game/integer_math.h"
#include "game/screen_shake.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t active, offset, world_y, sine, decay, child, wake, sleep, die; } shake;
constexpr uint32_t last_sample = 9;
native::Probe ignored("SHAKER2: nonpositive duration"), replaced("SHAKER2: replace active shake"),
              applied("shaker: apply offset"), wrapped("shaker: restart wave"), finished("shaker: clear offset");

int apply_offset(gsp_t *c)
{
    auto &r = c->r;
    native::hit(applied);
    const auto sine = rd_word(c,shake.sine + 16*r[A9]);
    r[A1] = r[A10] << 6;
    r[A1] = unsigned_quotient(c, r[A1], r[A11]);
    const auto attenuation = rd_word(c,shake.decay + 16*(64-r[A1]));
    const auto product = gsp_sext(sine,c->fs[1])*attenuation;
    const auto offset = gsp_sra(c,product,5)*gsp_zext(r[A11],c->fs[1]);
    wr_long(c,shake.offset,offset);
    if (--r[A9] == 0) {
        native::hit(wrapped);
        r[A9] = last_sample;
    }
    r[A14] = rd_long(c,shake.world_y);
    r[A1] = gsp_add(c,offset,r[A14],0);
    wr_long(c,shake.world_y,r[A1]);
    return sleep(c,shake.sleep,1,shake.wake);
}

int begin_wave(gsp_t *c)
{
    c->r[A9] = last_sample;
    c->r[A11] = c->r[A10];
    return apply_offset(c);
}

int wake(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_long(c,shake.offset);
    r[A1] = gsp_sub(c,rd_long(c,shake.world_y),r[A14],0);
    wr_long(c,shake.world_y,r[A1]);
    if (--r[A10]) return apply_offset(c);
    native::hit(finished);
    r[A14] = 0; c->z = 1;
    wr_word(c,shake.active,0);
    wr_word(c,shake.offset,0);
    return die(c,shake.die);
}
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

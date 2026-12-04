#include "game/fast_walk.h"
#include "game/announcer_queue.h"
#include "game/circle_input.h"
#include "game/sound_effects.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
CircleSequence circle = {"std_walk_fast",
    {G::J_AWAY, G::J_DOWN_AWAY, G::J_DOWN, G::J_DOWN_TOWARD, G::J_TOWARD, G::J_UP_TOWARD, G::J_UP, G::J_UP_AWAY}, 0,
    {"DOINK::__blk267.lp0.wake", "DOINK::lp?270.wake", "DOINK::lp?272.wake", "DOINK::lp?274.wake", "DOINK::lp?276.wake",
     "DOINK::lp?278.wake", "DOINK::lp?280.wake", "DOINK::lp?282.wake", "DOINK::lp?284.wake"}};
enum Phase { first_off, second_on, second_off, after_flash, second_honk, third_honk, wait_end, last_off };
const char *const phase_names[] = {"DOINK::__blk267.go.wake1", "DOINK::__blk267.go.wake2", "DOINK::__blk267.go.wake3",
    "DOINK::__blk267.go.wake4", "DOINK::__blk267.go.wake5", "DOINK::__blk267.go.wake6", "DOINK::__blk267.tag.wake1", "DOINK::__blk267.tag.wake2"};
uint32_t wakes[8], sucide;
native::Probe active("fast walk: active"), blocked("fast walk: blocked"), started("fast walk: started"),
    clown("fast walk: Doink"), honk("fast walk: honk"), ended("fast walk: ended");

int start(gsp_t *c) { return circle.restart(c); }
int gate(gsp_t *c, uint32_t fighter)
{
    c->r[A0] = rd_word(c, fighter + P::WALK_FAST);
    set_result_flags(c, c->r[A0]);
    if (c->r[A0]) { native::hit(active); return start(c); }
    if (gsp_sub(c, rd_word(c, fighter + P::PLYRMODE), P::MODE_NORMAL, 0)) {
        native::hit(blocked);
        return start(c);
    }
    return circle.listen(c);
}
bool begin_window(gsp_t *, uint32_t) { return true; }

void flash(gsp_t *c, uint32_t fighter, bool on)
{
    if (on) wr_word(c, fighter + P::OBJ_CONST, 0x0101);
    const auto control = rd_word(c, fighter + P::OBJ_CONTROL);
    set_result_flags(c, control);
    auto &result = c->r[A14];
    result = (control & ~15u) | (on ? eq::display::M_CONNON : eq::sys::DMAWNZ);
    c->z = result == 0;
    wr_word(c, fighter + P::OBJ_CONTROL, result);
}
bool doink(gsp_t *c, uint32_t fighter)
{
    c->r[A0] = gsp_sub(c, rd_word(c, fighter + P::WRESTLERNUM), 6, 0);
    return c->z;
}
int finish(gsp_t *c, uint32_t fighter)
{
    if (gsp_sub(c, rd_word(c, fighter + P::PLYRMODE), P::MODE_NORMAL, 0)) return start(c);
    wr_word(c, fighter + P::WALK_FAST, 15 * 60);
    const bool is_doink = doink(c, fighter);
    if (is_doink) { native::hit(clown); wr_long(c, fighter + P::OBJ_YVEL, 0x30000); }
    c->r[A0] = is_doink ? 0x211 : 0x17e;
    set_result_flags(c, c->r[A0]);
    if (!call_cpp<add_voice>(c)) return 1;
    flash(c, fighter, true);
    native::hit(started);
    return sleep(c, circle.prcslp, 3, wakes[first_off]);
}

int play_honk(gsp_t *c, Phase next)
{
    c->r[A0] = 0xb2;
    set_result_flags(c, c->r[A0]);
    if (!call_cpp<play_sound_effect>(c)) return 1;
    native::hit(honk);
    return sleep(c, circle.prcslp, next == wait_end ? 5 : 18, wakes[next]);
}
int after_flashes(gsp_t *c)
{
    if (doink(c, resume_input_window(c).fighter)) return play_honk(c, second_honk);
    return sleep(c, circle.prcslp, 5, wakes[wait_end]);
}
int wait(gsp_t *c)
{
    const auto fighter = resume_input_window(c).fighter;
    c->r[A0] = rd_word(c, fighter + P::WALK_FAST);
    set_result_flags(c, c->r[A0]);
    if (c->r[A0]) return sleep(c, circle.prcslp, 5, wakes[wait_end]);
    flash(c, fighter, true);
    return sleep(c, circle.prcslp, 3, wakes[last_off]);
}
}
bool register_fast_walk(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_voice_queue(s);
    bind_sound_effects(s);
    sucide = s("SUCIDE");
    if (!CircleInput<circle, start, gate, begin_window, finish>::bind(s, std::make_index_sequence<8>{})) return false;
    const gsp_native_fn handlers[] = {
        [](gsp_t *c){ flash(c, resume_input_window(c).fighter, false); return sleep(c,circle.prcslp,3,wakes[second_on]); },
        [](gsp_t *c){ flash(c, resume_input_window(c).fighter, true); return sleep(c,circle.prcslp,3,wakes[second_off]); },
        [](gsp_t *c){ flash(c, resume_input_window(c).fighter, false); set_result_flags(c,30); return sleep(c,circle.prcslp,30,wakes[after_flash]); },
        after_flashes, [](gsp_t *c){ return play_honk(c, third_honk); }, [](gsp_t *c){ return play_honk(c, wait_end); },
        wait, [](gsp_t *c){ flash(c, resume_input_window(c).fighter, false); native::hit(ended); return die(c,sucide); }
    };
    for (unsigned i = 0; i < std::size(wakes); ++i) {
        wakes[i] = s(phase_names[i]);
        if (!error.empty()) return false;
        if (!gsp_native_register_entry(wakes[i], handlers[i], circle.entry)) { error = "cannot register fast walk"; return false; }
    }
    return true;
}
}

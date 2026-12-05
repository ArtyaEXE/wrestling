#include "game/fighter_motion.h"
#include "game/fast_walk.h"
#include "game/announcer_queue.h"
#include "game/circle_input.h"
#include "game/sound_effects.h"
#include "game/native_entries.h"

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
    const MoveInputCheck check(c);
    if (check.read_word(fighter + P::WALK_FAST, A0)) { native::hit(active); return start(c); }
    if (!check.equal(fighter_word(c, fighter, FighterWord::mode), P::MODE_NORMAL)) {
        native::hit(blocked);
        return start(c);
    }
    return circle.listen(c);
}
bool begin_window(gsp_t *, uint32_t) { return true; }

void flash(gsp_t *c, uint32_t fighter, bool on)
{
    if (on) wr_word(c, fighter + P::OBJ_CONST, 0x0101);
    const MoveInputCheck check(c);
    const auto control = rd_word(c, fighter + P::OBJ_CONTROL);
    const auto result = (control & ~15u) | (on ? eq::display::M_CONNON : eq::sys::DMAWNZ);
    check.flags(control);
    check.publish(A14, result);
    check.zero_flag(result == 0);
    wr_word(c, fighter + P::OBJ_CONTROL, result);
}
bool doink(gsp_t *c, uint32_t fighter)
{
    constexpr uint32_t doink_index = 6;
    const MoveInputCheck check(c);
    const auto wrestler = fighter_word(c, fighter, FighterWord::character);
    const bool is_doink = check.equal(wrestler, doink_index);
    check.publish(A0, wrestler - doink_index);
    return is_doink;
}
int finish(gsp_t *c, uint32_t fighter)
{
    if (!MoveInputCheck(c).equal(fighter_word(c, fighter, FighterWord::mode), P::MODE_NORMAL)) return start(c);
    wr_word(c, fighter + P::WALK_FAST, 15 * 60);
    const bool is_doink = doink(c, fighter);
    if (is_doink) { native::hit(clown); wr_long(c, fighter + P::OBJ_YVEL, 0x30000); }
    if (!enqueue_voice_clip(c, is_doink ? 0x211 : 0x17e)) return 1;
    flash(c, fighter, true);
    native::hit(started);
    return sleep(c, circle.prcslp, 3, wakes[first_off]);
}

int play_honk(gsp_t *c, Phase next)
{
    if (!play_sound_from_input_task(c, 0xb2)) return 1;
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
    if (MoveInputCheck(c).read_word(fighter + P::WALK_FAST, A0))
        return sleep(c, circle.prcslp, 5, wakes[wait_end]);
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
        [](gsp_t *c){ flash(c, resume_input_window(c).fighter, false); MoveInputCheck(c).flags(30); return sleep(c,circle.prcslp,30,wakes[after_flash]); },
        after_flashes, [](gsp_t *c){ return play_honk(c, third_honk); }, [](gsp_t *c){ return play_honk(c, wait_end); },
        wait, [](gsp_t *c){ flash(c, resume_input_window(c).fighter, false); native::hit(ended); return die(c,sucide); }
    };
    for (unsigned i = 0; i < std::size(wakes); ++i) {
        wakes[i] = s(phase_names[i]);
        if (!error.empty()) return false;
        if (!register_native_entry(wakes[i], handlers[i], circle.entry)) { error = "cannot register fast walk"; return false; }
    }
    return true;
}
}

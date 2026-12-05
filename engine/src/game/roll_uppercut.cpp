// BRET.ASM: hrt_roll_uppercut. Restarting sleeps one tick before arming the
// first input. The next two edges share a deadline.
#include "game/fighter_motion.h"
#include "game/roll_uppercut.h"
#include "game/sound_effects.h"
#include "game/switch_input.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sound_h;
enum Step { down, toward, punch };
struct Input { uint32_t value, ignored, wake; };
Input steps[] = {{G::J_DOWN, 0}, {G::J_TOWARD, G::J_UP | G::J_DOWN}, {G::B_SPUNCH, G::J_ALL}};
uint32_t prcslp, arm_wake, animation;
native::Probe armed("roll uppercut: armed"), expired("roll uppercut: timeout"), busy("roll uppercut: move pending"),
    idle("roll uppercut: waiting"), wrong("roll uppercut: wrong input"), matched("roll uppercut: input accepted"),
    locked("roll uppercut: uninterruptible"), frozen("roll uppercut: immobilized"), blocked("roll uppercut: blocked mode"),
    queued("roll uppercut: queued");

int restart(gsp_t *c) { return sleep(c, prcslp, 1, arm_wake); }

int arm(gsp_t *c)
{
    native::hit(armed);
    arm_input_window(c);
    return sleep(c, prcslp, 1, steps[down].wake);
}

int finish(gsp_t *c, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (check.animation_locked(fighter)) { native::hit(locked); return restart(c); }
    if (check.read_word(fighter + P::IMMOBILIZE_TIME, A14)) { native::hit(frozen); return restart(c); }
    const auto fighter_mode = fighter_word(c, fighter, FighterWord::mode);
    check.publish(A0, fighter_mode);
    for (const auto mode : {P::MODE_ONTURNBKL, P::MODE_HEADHOLD, P::MODE_HEADHELD}) {
        if (check.equal(fighter_mode, mode)) { native::hit(blocked); return restart(c); }
    }
    if (!play_move_sound(c, S::W_BRET, S::GRABFLING_T1) ||
        !play_move_sound(c, S::W_BRET, S::GRABFLING_T2)) return 1;
    check.flags(animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    check.zero_flag(true);
    wr_word(c, fighter + P::RUN_TIME, 0);
    native::hit(queued);
    return restart(c);
}

template<Step step>
int read_input(gsp_t *c)
{
    const auto &input = steps[step];
    const auto window = resume_input_window(c);
    switch (read_switch_edge(c, window, input.value, input.ignored)) {
    case SwitchEdge::expired: native::hit(expired); return restart(c);
    case SwitchEdge::pending: native::hit(busy); return restart(c);
    case SwitchEdge::waiting: native::hit(idle); return sleep(c, prcslp, 1, input.wake);
    case SwitchEdge::wrong: native::hit(wrong); return restart(c);
    case SwitchEdge::matched: break;
    }
    native::hit(matched);
    if constexpr (step == punch) {
        return finish(c, window.fighter);
    } else {
        if constexpr (step == down) {
            publish_input_window(c, eq::display::TSEC);
            set_result_flags(c, eq::display::TSEC);
        }
        return sleep(c, prcslp, 1, steps[step + 1].wake);
    }
}
}

bool register_roll_uppercut(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    const auto entry = s("hrt_roll_uppercut");
    prcslp = s("PRCSLP");
    animation = s("hrt_roll_uppercut_anim");
    arm_wake = s("BRET::__blk206.reset.wake");
    steps[down].wake = s("BRET::lp?209.wake");
    steps[toward].wake = s("BRET::lp?211.wake");
    steps[punch].wake = s("BRET::lp?213.wake");
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : std::initializer_list<std::pair<uint32_t, gsp_native_fn>>{
             {entry, restart}, {arm_wake, arm}, {steps[down].wake, read_input<down>},
             {steps[toward].wake, read_input<toward>}, {steps[punch].wake, read_input<punch>}}) {
        if (!register_native_entry(addr, fn, "hrt_roll_uppercut")) {
            error = "cannot register Bret's roll uppercut";
            return false;
        }
    }
    return true;
}
}

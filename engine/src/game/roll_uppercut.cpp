// BRET.ASM: hrt_roll_uppercut. A8 holds the fighter and A11 the shared
// deadline. Restarting sleeps one tick before arming the first input.
#include "game/roll_uppercut.h"
#include "game/sound_effects.h"
#include "game/switch_input.h"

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
    c->r[A11] = 0; // The countdown wraps while waiting for the first down.
    c->z = 1;
    return sleep(c, prcslp, 1, steps[down].wake);
}

int finish(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, r[A8] + P::ANIMODE);
    set_result_flags(c, r[A0]);
    c->z = !(r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) { native::hit(locked); return restart(c); }
    r[A14] = rd_word(c, r[A8] + P::IMMOBILIZE_TIME);
    set_result_flags(c, r[A14]);
    if (r[A14]) { native::hit(frozen); return restart(c); }
    r[A0] = rd_word(c, r[A8] + P::PLYRMODE);
    for (const auto mode : {P::MODE_ONTURNBKL, P::MODE_HEADHOLD, P::MODE_HEADHELD}) {
        if (!gsp_sub(c, r[A0], mode, 0)) { native::hit(blocked); return restart(c); }
    }
    if (!play_move_sound(c, S::W_BRET, S::GRABFLING_T1) ||
        !play_move_sound(c, S::W_BRET, S::GRABFLING_T2)) return 1;
    set_result_flags(c, animation);
    wr_long(c, r[A8] + P::SPECIAL_MOVE_ADDR, animation);
    r[A0] = 0;
    c->z = 1;
    wr_word(c, r[A8] + P::RUN_TIME, 0);
    native::hit(queued);
    return restart(c);
}

template<Step step>
int read_input(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = gsp_sub(c, r[A11], 1, 0);
    if (!r[A11]) { native::hit(expired); return restart(c); }
    r[A0] = rd_long(c, r[A8] + P::SPECIAL_MOVE_ADDR);
    set_result_flags(c, r[A0]);
    if (r[A0]) { native::hit(busy); return restart(c); }
    const auto &input = steps[step];
    r[A0] = new_wrestler_switches(c) & ~input.ignored;
    c->z = r[A0] == 0;
    if (!r[A0]) { native::hit(idle); return sleep(c, prcslp, 1, input.wake); }
    if (gsp_sub(c, r[A0], input.value, 0)) { native::hit(wrong); return restart(c); }
    native::hit(matched);
    if constexpr (step == punch) {
        return finish(c);
    } else {
        if constexpr (step == down) {
            r[A11] = eq::display::TSEC;
            set_result_flags(c, r[A11]);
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
        if (!gsp_native_register_entry(addr, fn, "hrt_roll_uppercut")) {
            error = "cannot register Bret's roll uppercut";
            return false;
        }
    }
    return true;
}
}

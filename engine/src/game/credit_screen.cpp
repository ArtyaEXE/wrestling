// AUDIT.ASM: player input and timeouts on the players-per-credit screen.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, buttons, sound, blank, wipe, create, attract, suicide;
} credits;
constexpr uint32_t kStart[] = {0xff906d50u, 0xff906ea0u}, kSleep[] = {0xff906d70u, 0xff906ec0u};
constexpr uint32_t kWake[] = {0xff906db0u, 0xff906f00u}, kButtons[] = {0xff906de0u, 0xff906f30u};
constexpr uint32_t kSound[] = {0xff906df0u, 0xff906f40u}, kPlayed[] = {0xff906e40u, 0xff906f90u};
constexpr uint32_t kIdle[] = {0xff906e70u, 0xff906fa0u}, kExit = 0xff906e60u, kCheckTimeout = 0xff906e80u;
constexpr uint32_t kBlanked = 0xff906fe0u, kWiped = 0xff907010u, kRestart = 0xff907050u, kCreated = 0xff9070d0u;
native::Probe tick("credits screen: a tick"), pressed("credits screen: a button"), extended("credits screen: 10 s more");

int resume_caller(gsp_t *c)
{
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = 0xff907130u;
    return 1;
}

int close_page(gsp_t *c) { return native::call_original(c, credits.blank, kBlanked); }

int restart_attract(gsp_t *c)
{
    c->r[A1] = eq::game::AMODE_PID;
    c->r[A7] = native::mov(c, credits.attract);
    return native::call_original(c, credits.create, kCreated);
}

template<unsigned Phase>
int sleep_tick(gsp_t *c) { return sleep(c, credits.sleep, 1, kWake[Phase]); }

template<unsigned Phase>
int start_wait(gsp_t *c)
{
    if constexpr (Phase == 1) native::hit(extended);
    const auto seconds = Phase == 0 ? 4u : 10u;
    c->r[A11] = native::mov(c, seconds * eq::display::TSEC);
    return sleep_tick<Phase>(c);
}

template<unsigned Phase>
int read_input(gsp_t *c)
{
    native::hit(tick);
    return native::call_original(c, credits.buttons, kButtons[Phase]);
}

int first_timeout(gsp_t *c)
{
    if (native::mov(c, c->r[A10])) return resume_caller(c);
    return start_wait<1>(c);
}

template<unsigned Phase>
int idle_tick(gsp_t *c)
{
    if (--c->r[A11]) return sleep_tick<Phase>(c);
    if constexpr (Phase == 0) return first_timeout(c);
    return close_page(c);
}

template<unsigned Phase>
int play_sound(gsp_t *c)
{
    native::hit(pressed);
    c->r[A0] = native::mov(c, eq::sound_h::bounce_snd);
    return native::call_original(c, credits.sound, kPlayed[Phase]);
}

int first_sound_played(gsp_t *c)
{
    return native::mov(c, c->r[A10]) ? resume_caller(c) : close_page(c);
}

template<unsigned Phase>
int after_input(gsp_t *c) { return c->z ? idle_tick<Phase>(c) : play_sound<Phase>(c); }
} // namespace

bool register_credit_screen(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    credits = {s("PRCSLP"), s("get_all_buttons_cur2"), s("triple_sound"), s("display_blank"), s("WIPEOUT"),
               s("GETPRC"), s("attract_mode"), s("SUCIDE")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {kStart[0], start_wait<0>, "credits: four seconds"}, {kStart[1], start_wait<1>, "credits: ten more seconds"},
        {kSleep[0], sleep_tick<0>, "credits: wait"}, {kSleep[1], sleep_tick<1>, "credits: extended wait"},
        {kWake[0], read_input<0>, "credits: read buttons"}, {kWake[1], read_input<1>, "credits: read buttons again"},
        {kButtons[0], after_input<0>, "credits: check input"}, {kButtons[1], after_input<1>, "credits: check extended input"},
        {kSound[0], play_sound<0>, "credits: sound"}, {kSound[1], play_sound<1>, "credits: extended sound"},
        {kIdle[0], idle_tick<0>, "credits: idle"}, {kIdle[1], idle_tick<1>, "credits: extended idle"},
        {kPlayed[0], first_sound_played, "credits: button exit"}, {kPlayed[1], close_page, "credits: close after button"},
        {kExit, close_page, "credits: close page"}, {kCheckTimeout, first_timeout, "credits: check timeout"},
        {s("KILL_CRD"), close_page, "KILL_CRD"}, {s("KILL_CRD2"), resume_caller, "KILL_CRD2"},
        {kBlanked, [](gsp_t *c){ return native::call_original(c, credits.wipe, kWiped); }, "credits: wipe"},
        {kWiped, [](gsp_t *c){ return sleep(c, credits.sleep, 1, kRestart); }, "credits: wait after wipe"},
        {kRestart, restart_attract, "credits: restart attract mode"}, {kCreated, [](gsp_t *c){ return die(c, credits.suicide); }, "credits: finished"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

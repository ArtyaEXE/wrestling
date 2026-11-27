// DCSSOUND.ASM: pull the next call from the circular announcer queue once the last call has finished.
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t process, read, write, first, end, endless, channels, send, voice, effect;
    uint32_t sleep, loop, voice_wake, effect_wake;
} queue;
struct { uint32_t flag, dummy, wake, die, cheer; } crowd;
native::Probe crowd_start("DO_CROWD_ANYWAY: play crowd clip"), crowd_busy("DO_CROWD_ANYWAY: crowd clip still playing"),
              crowd_marker("CROWD_DUMMY: timed marker"), marker_done("CROWD_DUMMY: marker expired");
native::Probe idle("ANNOUNCE_VOICE: nothing queued"), skip("ANNOUNCE_VOICE: negative queue entry"),
              wrapped("ANNOUNCE_VOICE: queue wrapped"), voice("ANNOUNCE_VOICE: an announcer call"),
              effect("ANNOUNCE_VOICE: a sound effect"), stopped("FIND_AND_KILL_ENDLESS: killed"),
              quiet("FIND_AND_KILL_ENDLESS: none");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

bool stop_endless_sound(gsp_t *c)
{
    for (auto reg : {A0, A1, A3, A14}) gsp_push(c, c->r[reg]);
    c->r[A0] = observed(c, rd_word(c, queue.endless));
    if (c->r[A0]) {
        native::hit(stopped);
        c->r[A14] = gsp_add(c, queue.channels, (c->r[A0] - 1) * 128, 0);
        c->r[A1] = 0;
        wr_long(c, rd_long(c, c->r[A14]), 0);
        c->r[A0] = rd_long(c, c->r[A14] + 32);
        wr_long(c, c->r[A0], 0);
        c->r[A14] += 64;
        c->r[A3] = observed(c, rd_word(c, c->r[A14]));
        if (!call(c, queue.send)) return false; // TODO(sound): direct SNDSND.
        c->r[A3] = 0;
        c->z = 1;
        wr_word(c, queue.endless, 0);
    } else {
        native::hit(quiet);
    }
    for (auto reg : {A14, A3, A1, A0}) c->r[reg] = gsp_pop(c);
    return true;
}

bool play_crowd_response(gsp_t *c)
{
    auto &r = c->r;
    native::push_regs(c, {A0,A1,A3,A5});
    r[A0] = rd_word(c, r[A3] - 16);
    { Frame draw(c); rndrng0(c); }
    r[A4] = gsp_add(c, r[A0] * 64, r[A3], 0);
    r[A0] = observed(c, rd_word(c, crowd.flag));
    if (!r[A0]) {
        native::hit(crowd_start);
        r[A0] = r[A4];
        r[A3] = observed(c, rd_word(c, r[A0]));
        if (!call(c, queue.send)) return false;
        r[A9] = rd_word(c, r[A0] + 16);
        observed(c, crowd.dummy);
        if (!create(c, eq::game::CROWD_SOUND_PID, crowd.dummy)) return false;
    } else native::hit(crowd_busy);
    r[A0] = r[A4];
    r[A3] = observed(c, rd_word(c, r[A0] + 32));
    c->z = (r[A3] & eq::game::C_RANDOM) == 0;
    if (!c->z) r[A4] = observed(c, rd_word(c, r[A0] + 48));
    if (!call(c, crowd.cheer)) return false;
    native::pop_regs(c, {A5,A3,A1,A0});
    return true;
}

int mark_crowd_clip(gsp_t *c)
{
    native::hit(crowd_marker);
    gsp_st(c, crowd.flag, 0, 1);
    observed(c, c->r[A9]);
    return sleep(c, queue.sleep, c->r[A9], crowd.wake);
}

int end_crowd_clip(gsp_t *c)
{
    native::hit(marker_done);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, crowd.flag, 0, 0);
    return die(c, crowd.die);
}

int poll_next_tick(gsp_t *c)
{
    observed(c, queue.process);
    return sleep(c, LoopSleep{queue.loop}, 1, queue.process);
}

int announce(gsp_t *c)
{
    c->r[A1] = rd_long(c, queue.write);
    c->r[A2] = rd_long(c, queue.read);
    if (!gsp_sub(c, c->r[A2], c->r[A1], 0)) {
        native::hit(idle);
        return poll_next_tick(c);
    }
    c->r[A0] = rd_word(c, c->r[A2]);
    c->r[A2] += 16;
    if (!gsp_sub(c, c->r[A2], queue.end, 0)) {
        native::hit(wrapped);
        c->r[A2] = queue.first;
    }
    wr_long(c, queue.read, c->r[A2]);
    if (static_cast<int32_t>(c->r[A0]) < 0) {
        native::hit(skip);
        return poll_next_tick(c);
    }
    gsp_sub(c, c->r[A0], 0xe0, 0);
    const bool spoken = !(c->n ^ c->v);
    native::hit(spoken ? voice : effect);
    if (!call_cpp<stop_endless_sound>(c)) return 1;
    if (!call(c, spoken ? queue.voice : queue.effect)) return 1; // TODO(sound): direct sound channel routines.
    return sleep(c, queue.sleep, c->r[A0], spoken ? queue.voice_wake : queue.effect_wake);
}
} // namespace

bool register_announcer_queue(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    queue = {s("ANNOUNCE_VOICE"), s("CURRENT_ANN_QUEUE"), s("NEXT_ANN_QUEUE"), s("ANNOUNCE_QUEUE"),
             s("EOF_ANNOUNCE_QUEUE"), s("ENDLESS_SOUND"), s("WHICH_CHANNEL"), s("SNDSND"), s("announcer_sound"),
             s("triple_sound"), s("PRCSLP"), s("PRCLSP"), s("DCSSOUND::NO_RESET_QUEUE2.wake"), s("DCSSOUND::DO_TRIPLE_SOUND.wake")};
    bind_random(s);
    bind_process_lists(s);
    crowd = {s("crowd_dummy_exists"), s("CROWD_DUMMY"), s("DCSSOUND::CROWD_DUMMY.wake"), s("SUCIDE"), s("crowd_cheer")};
    const auto response = s("DO_CROWD_ANYWAY"), stop = s("FIND_AND_KILL_ENDLESS");
    if (!error.empty()) return false;
    for (auto addr : {queue.process, queue.voice_wake, queue.effect_wake}) {
        if (!gsp_native_register(addr, 1, announce, "ANNOUNCE_VOICE")) {
            error = "cannot register announcer process";
            return false;
        }
    }
    if (!gsp_native_register(crowd.dummy, 1, mark_crowd_clip, "CROWD_DUMMY") ||
        !gsp_native_register(crowd.wake, 1, end_crowd_clip, "CROWD_DUMMY wake") ||
        !gsp_native_register(response, 1, [](gsp_t *c) { return play_crowd_response(c) ? returns(c) : 1; }, "DO_CROWD_ANYWAY") ||
        !gsp_native_register(stop, 1, [](gsp_t *c){ return stop_endless_sound(c) ? returns(c) : 1; }, "FIND_AND_KILL_ENDLESS")) {
        error = "cannot register crowd or endless sound routines";
        return false;
    }
    return true;
}
} // namespace wwf::game

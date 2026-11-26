// DCSSOUND.ASM: pull the next call from the circular announcer queue once the last call has finished.
#include "game/game.h"

namespace wwf::game {
namespace {
struct {
    uint32_t process, read, write, first, end, endless, channels, send, voice, effect;
    uint32_t sleep, loop, voice_wake, effect_wake;
} queue;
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
    const auto stop = s("FIND_AND_KILL_ENDLESS");
    if (!error.empty()) return false;
    for (auto addr : {queue.process, queue.voice_wake, queue.effect_wake}) {
        if (!gsp_native_register(addr, 1, announce, "ANNOUNCE_VOICE")) {
            error = "cannot register announcer process";
            return false;
        }
    }
    if (!gsp_native_register(stop, 1, [](gsp_t *c){ return stop_endless_sound(c) ? returns(c) : 1; }, "FIND_AND_KILL_ENDLESS")) {
        error = "cannot register endless sound stop";
        return false;
    }
    return true;
}
} // namespace wwf::game

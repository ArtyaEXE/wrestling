// DCSSOUND.ASM: channel volume commands and the timed fade to silence.
#include "game/game.h"

namespace wwf::game {
namespace {
struct { uint32_t adjust, send, set_volume, sleep, suicide; } audio;
constexpr uint32_t kAdjustment = 0xff8b8650u, kUpperBound = 0xff8b8680u, kGood = 0xff8b86b0u;
constexpr uint32_t kBad = 0xff8b86c0u, kStart = 0xff8b86e0u, kNext = 0xff8b8720u, kSent = 0xff8b8780u;
constexpr uint32_t kWake = 0xff8b87c0u, kLast = 0xff8b87d0u, kSilent = 0xff8b8810u;
constexpr uint32_t kCommandSent = 0xff8b88a0u, kDataSent = 0xff8b8930u;
native::Probe volumeSent("SET_LOWER_VOL: a channel volume sent"), fadeStep("FADE_MASTER_VOL: a step"),
              invalid("FADE_MASTER_VOL: the operator's volume out of range (28)");

int send_command(gsp_t *c)
{
    native::hit(volumeSent);
    c->r[A3] = gsp_add(c, 0x55ab, c->r[A1], 0);
    return native::call_original(c, audio.send, kCommandSent);
}

int send_volume(gsp_t *c)
{
    const auto value = native::mov(c, c->r[A0]);
    c->r[A0] = value << 8;
    c->r[A3] = c->r[A0] | (~value & 0xffu);
    c->c = 0;
    c->z = c->r[A3] == 0;
    return native::call_original(c, audio.send, kDataSent);
}

int silence(gsp_t *c)
{
    c->r[A0] = 0;
    c->r[A1] = native::mov(c, c->r[A11]);
    return native::call_original(c, audio.set_volume, kSilent);
}

int next_fade_step(gsp_t *c)
{
    native::hit(fadeStep);
    c->r[A10] -= c->r[A9];
    c->r[A0] = gsp_srl(c, c->r[A10], 16);
    c->r[A1] = native::mov(c, c->r[A11]);
    return native::call_original(c, audio.set_volume, kSent);
}

int start_fade(gsp_t *c)
{
    c->r[A10] = c->r[A0] << 16;
    c->r[A9] = c->r[A8] ? c->r[A10] / c->r[A8] : c->r[A10];
    return next_fade_step(c);
}

int default_volume(gsp_t *c)
{
    native::hit(invalid);
    c->r[A0] = 28;
    return start_fade(c);
}

int requested_volume(gsp_t *c)
{
    return c->r[A0] <= 255 ? start_fade(c) : default_volume(c);
}

int fade_after_sleep(gsp_t *c) { return --c->r[A8] ? next_fade_step(c) : silence(c); }
} // namespace

bool register_channel_volume(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    audio = {s("GET_ADJ"), s("SNDSND"), s("SET_LOWER_VOL"), s("PRCSLP"), s("SUCIDE")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {audio.set_volume, send_command, "SET_LOWER_VOL"}, {kCommandSent, send_volume, "SET_LOWER_VOL: volume and complement"},
        {s("FADE_MASTER_VOL"), [](gsp_t *c){ c->r[A0] = native::mov(c, 0x1c); return native::call_original(c, audio.adjust, kAdjustment); }, "FADE_MASTER_VOL"},
        {kAdjustment, requested_volume, "FADE_MASTER_VOL: validate adjustment"},
        {kUpperBound, [](gsp_t *c){ return static_cast<int32_t>(c->r[A0]) > 255 ? default_volume(c) : start_fade(c); }, "FADE_MASTER_VOL: upper bound"},
        {kGood, start_fade, "FADE_MASTER_VOL: valid adjustment"}, {kBad, default_volume, "FADE_MASTER_VOL: default"},
        {kStart, start_fade, "FADE_MASTER_VOL: start"}, {kNext, next_fade_step, "NEXT_FADE"},
        {kSent, [](gsp_t *c){ return sleep(c, audio.sleep, 1, kWake); }, "FADE_MASTER_VOL: wait"},
        {kWake, fade_after_sleep, "FADE_MASTER_VOL: resume"}, {kLast, silence, "FADE_MASTER_VOL: silence"},
        {kSilent, [](gsp_t *c){ return die(c, audio.suicide); }, "FADE_MASTER_VOL: done"}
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

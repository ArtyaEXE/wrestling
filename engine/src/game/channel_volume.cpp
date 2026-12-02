// DCSSOUND.ASM: channel volume commands and the timed fade to silence.
#include "game/cmos.h"
#include "game/sound_port.h"
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t sleep, wake, suicide; } audio;
native::Probe volumeSent("SET_LOWER_VOL: a channel volume sent"), fadeStep("FADE_MASTER_VOL: a step"),
              invalid("FADE_MASTER_VOL: the operator's volume out of range (28)");

struct { uint32_t process, done, pulse, volume, resetting, control, output; } reset;

int start_sound_reset(gsp_t *c)
{
    push_process_return(c, reset.done);
    c->r[A14] = 1;
    wr_word(c, reset.resetting, 1);
    c->r[A1] = rd_long(c, reset.control);
    wr_word(c, c->r[A1], eq::sys::SNDRSTBIT | 32);
    wr_word(c, c->r[A1], 32);
    return sleep(c, audio.sleep, 2, reset.pulse);
}

int pulse_sound_port(gsp_t *c)
{
    gsp_wr(c, rd_long(c, reset.output), 8, c->r[A14]);
    return sleep(c, audio.sleep, 4, reset.volume);
}

int finish_sound_reset(gsp_t *c)
{
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJVOLUME}})) return 1;
    const auto level = c->r[A0] <= 255 ? c->r[A0] : 28u;
    const auto saved = c->r[A3];
    if (!call_cpp<send_sound_word>(c, {{A3, 0x55aa}}) ||
        !call_cpp<send_sound_word>(c, {{A3, (level << 8) | (~level & 255)}})) return 1;
    c->r[A3] = saved;
    store_master_volume(c, level);
    c->r[A14] = 0;
    c->z = 1;
    wr_word(c, reset.resetting, 0);
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = reset.process;
    return 1;
}

bool set_channel_volume(gsp_t *c, uint32_t channel, uint32_t value)
{
    native::hit(volumeSent);
    // SNDSND preserves its inputs. The second command pairs the level with its one's complement.
    if (!call_cpp<send_sound_word>(c, {{A3, 0x55ab + channel}})) return false;
    c->r[A0] = value << 8;
    return call_cpp<send_sound_word>(c, {{A3, c->r[A0] | (~value & 0xffu)}});
}

bool send_fade_volume(gsp_t *c, uint32_t value)
{
    const Frame frame(c);
    c->r[A0] = value;
    c->r[A1] = c->r[A11];
    return set_channel_volume(c, c->r[A11], value);
}

int next_fade_step(gsp_t *c)
{
    native::hit(fadeStep);
    c->r[A10] -= c->r[A9];
    if (!send_fade_volume(c, c->r[A10] >> 16)) return 1;
    return sleep(c, audio.sleep, 1, audio.wake);
}

int start_fade(gsp_t *c)
{
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJVOLUME}})) return 1;
    auto level = c->r[A0];
    if (level > 255) {
        native::hit(invalid);
        level = 28;
    }
    c->r[A10] = level << 16;
    // DIVU leaves the dividend in A9 on division by zero; DSJS then wraps the duration.
    c->r[A9] = c->r[A8] ? c->r[A10] / c->r[A8] : c->r[A10];
    return next_fade_step(c);
}

int resume_fade(gsp_t *c)
{
    if (--c->r[A8]) return next_fade_step(c);
    if (!send_fade_volume(c, 0)) return 1;
    return die(c, audio.suicide);
}
} // namespace

bool register_channel_volume(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_port(s);
    audio = {s("PRCSLP"), s("DCSSOUND::NEXT_FADE.wake"), s("SUCIDE")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("SET_LOWER_VOL"), [](gsp_t *c){ return set_channel_volume(c, c->r[A1], c->r[A0]) ? returns(c) : 1; }},
        {s("FADE_MASTER_VOL"), start_fade}, {audio.wake, resume_fade}
    };
    reset = {s("qsndrst_proc"), s("DCSSOUND::qsndrst_proc.after_qsndrst"), s("DCSSOUND::__here216.wake1"),
             s("DCSSOUND::__here216.wake2"), s("doing_dcs_reset"), s("_coin_counter_addr"), s("_sound_addr")};
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(reset.process, start_sound_reset, "qsndrst_proc") ||
        !gsp_native_register_entry(reset.pulse, pulse_sound_port, "QSNDRST pulse") ||
        !gsp_native_register_entry(reset.volume, finish_sound_reset, "QSNDRST volume") ||
        !gsp_native_register_entry(reset.done, [](gsp_t *c) { return die(c, audio.suicide); }, "qsndrst_proc done")) {
        error = "cannot register sound reset";
        return false;
    }
    for (const auto &[addr, fn] : entries) {
        if (!gsp_native_register(addr, 1, fn, "DCS channel volume")) {
            error = "cannot register channel volume";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game

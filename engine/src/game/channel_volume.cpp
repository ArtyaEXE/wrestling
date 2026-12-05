// DCSSOUND.ASM: channel volume commands and the timed fade to silence.
#include "game/cmos.h"
#include "game/audio_state.h"
#include "game/sound_port.h"
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t sleep, wake, suicide; } audio;
native::Probe volumeSent("SET_LOWER_VOL: a channel volume sent"), fadeStep("FADE_MASTER_VOL: a step"),
              invalid("FADE_MASTER_VOL: the operator's volume out of range (28)");

struct { uint32_t process, quiet, done, pulse, volume, resetting; } reset;
struct { uint32_t first, second; } theme;

template<unsigned Command>
int play_theme_part(gsp_t *c)
{
    set_result_flags(c, Command);
    if (!call_sound_word(c, Command)) return 1;
    constexpr unsigned delay = 8 * eq::display::TSEC;
    set_result_flags(c, delay);
    return sleep(c, audio.sleep, delay, Command == 14 ? theme.second : theme.first);
}

int begin_quiet_reset(gsp_t *c)
{
    c->r[A14] = 1;
    write_sound_task_word(c, reset.resetting, &audio::SoundTasks::resetting, 1, c->fs[0]);
    reset_sound_output(c);
    return sleep(c, audio.sleep, 2, reset.pulse);
}

int start_sound_reset(gsp_t *c)
{
    push_process_return(c, reset.done);
    return begin_quiet_reset(c);
}

int pulse_sound_port(gsp_t *c)
{
    pulse_sound_output(c, static_cast<uint8_t>(c->r[A14]));
    return sleep(c, audio.sleep, 4, reset.volume);
}

int finish_sound_reset(gsp_t *c)
{
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJVOLUME}})) return 1;
    const auto level = c->r[A0] <= 255 ? c->r[A0] : 28u;
    if (!apply_master_volume(c, level)) return 1;
    c->r[A14] = 0;
    c->z = 1;
    write_sound_task_word(c, reset.resetting, &audio::SoundTasks::resetting, 0, c->fs[0]);
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = reset.process;
    if (c->pc == reset.done) return die(c, audio.suicide);
    return 1;
}

bool set_channel_volume(gsp_t *c, uint32_t channel, uint32_t value)
{
    native::hit(volumeSent);
    // SNDSND preserves its inputs. The second command pairs the level with its one's complement.
    if (!call_sound_word(c, 0x55ab + channel)) return false;
    c->r[A0] = value << 8;
    return call_sound_word(c, c->r[A0] | (~value & 0xffu));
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

bool apply_master_volume(gsp_t *c, uint32_t level)
{
    const auto saved = c->r[A3];
    if (!call_sound_word(c, 0x55aa) ||
        !call_sound_word(c, (level << 8) | (~level & 255))) return false;
    c->r[A3] = saved;
    const auto crc = store_master_volume(c, level);
    // The old write leaves the CRC flags and clears carry when advancing between its CMOS bytes.
    set_result_flags(c, crc);
    c->c = 0;
    c->r[A0] = level;
    return true;
}

bool set_master_volume(gsp_t *c)
{
    const auto original = c->r[A0];
    if (!apply_master_volume(c, original & 255)) return false;
    c->r[A0] = original;
    return true;
}

bool register_channel_volume(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_port(s);
    audio = {s("PRCSLP"), s("DCSSOUND::NEXT_FADE.wake"), s("SUCIDE")};
    theme = {s("DCSSOUND::__blk226.loop.wake1"), s("DCSSOUND::__blk226.loop.wake2")};
    const auto title = s("wmania_tune"), fade = s("FADE_MASTER_VOL"), lower = s("SET_LOWER_VOL");
    reset = {s("qsndrst_proc"), s("QSNDRST"), s("DCSSOUND::qsndrst_proc.after_qsndrst"),
             s("DCSSOUND::__here216.wake1"), s("DCSSOUND::__here216.wake2"), s("doing_dcs_reset")};
    if (!error.empty()) return false;
    const auto master = s("set_volume");
    if (!gsp_native_register_entry(master, [](gsp_t *c) {
            return set_master_volume(c) ? returns(c) : 1;
        }, "set_volume") ||
        !gsp_native_register_entry(title, play_theme_part<11>, "wmania_tune") ||
        !gsp_native_register_entry(theme.first, play_theme_part<14>, "wmania_tune: first repeat") ||
        !gsp_native_register_entry(theme.second, play_theme_part<13>, "wmania_tune: second repeat") ||
        !gsp_native_register_entry(fade, start_fade, "FADE_MASTER_VOL") ||
        !gsp_native_register_entry(audio.wake, resume_fade, "FADE_MASTER_VOL: next step") ||
        !gsp_native_register_entry(reset.process, start_sound_reset, "qsndrst_proc") ||
        !gsp_native_register_entry(reset.quiet, begin_quiet_reset, "QSNDRST") ||
        !gsp_native_register_entry(reset.pulse, pulse_sound_port, "QSNDRST pulse") ||
        !gsp_native_register_entry(reset.volume, finish_sound_reset, "QSNDRST volume") ||
        !gsp_native_register_entry(reset.done, [](gsp_t *c) { return die(c, audio.suicide); }, "qsndrst_proc done")) {
        error = "cannot register sound processes";
        return false;
    }
    if (!gsp_native_register(lower, 1, [](gsp_t *c){ return set_channel_volume(c, c->r[A1], c->r[A0]) ? returns(c) : 1; }, "SET_LOWER_VOL")) {
        error = "cannot register channel volume";
        return false;
    }
    return true;
}
} // namespace wwf::game

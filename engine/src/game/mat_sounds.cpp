// DCSSOUND.ASM chooses the sound-board commands for walking, running and landing.
#include "game/mat_sounds.h"
#include "game/match_sound_data.h"
#include "game/sound_effects.h"

namespace wwf::game {
namespace {
uint32_t bounce, run, heavy;
native::Probe landed("SMALL_BOUNCE"), stepped("SMALL_RUN"), impact("HIT_THE_MAT"), walking("WALK_SOUND");

} // namespace

MatSoundCue mat_sound_cue(MatSound sound)
{
    switch (sound) {
    case MatSound::walk:
        native::hit(walking);
        return {};
    case MatSound::run:
        native::hit(stepped);
        return {0, run, sound_data::ClipTable::mat_run};
    case MatSound::bounce:
        native::hit(landed);
        return {0, bounce, sound_data::ClipTable::mat_bounce};
    case MatSound::heavy_landing:
        native::hit(impact);
        return {0xc1, heavy, sound_data::ClipTable::mat_impact};
    }
    return {};
}

uint32_t walking_sound(uint32_t beam)
{
    return 0x46 + (beam & 1);
}

void bind_mat_sounds(const Symbols &s)
{
    bind_random(s);
    bounce = s("small_bounce_sounds");
    run = s("small_run_sounds");
    heavy = s("MAT_HITS");
    bind_sound_effects(s);
}

}

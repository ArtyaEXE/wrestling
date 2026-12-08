"""Check the mixed menu output against the owner's extracted DCS music and effects."""
from array import array
from math import sqrt
from pathlib import Path
import subprocess
import sys
import tempfile
import wave


engine, sounds = (Path(arg).resolve() for arg in sys.argv[1:])
rate = 48000
board_rate = 31250


def samples(path, stereo=False):
    with wave.open(str(path)) as wav:
        result = array('h', wav.readframes(wav.getnframes()))
        if sys.byteorder != 'little':
            result.byteswap()
        return result if stereo else result[::wav.getnchannels()]


def frame_sample(frame):
    return frame * rate * 506 * 289 // 8000000


def check_clip(output, wav_name, start, source_offset=0, reference=None):
    clip = samples(sounds / wav_name)
    actual, expected = [], []
    for i in range(0, 9000, 3):
        sample = output[start + i]
        if reference is not None:
            sample -= reference[start + i]
        pos = source_offset + i * board_rate / rate
        j = int(pos)
        actual.append(sample)
        expected.append(clip[j] + (pos - j) * (clip[j + 1] - clip[j]))
    dot = sum(a * b for a, b in zip(actual, expected))
    norm = sqrt(sum(a * a for a in actual) * sum(b * b for b in expected))
    assert norm and dot / norm > 0.95, (wav_name, start, dot / norm if norm else 0)


(engine.parent / 'test_tmp').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as temp:
    def capture(name, frames, *inputs, menu=True, options=(), stereo=False, cmos=''):
        out = Path(temp) / (name + '.wav')
        args = [str(engine), '--headless', str(frames), '--cmos', str(cmos),
                '--sound', str(sounds), '--audio-out', str(out)]
        if menu:
            args.append('--main-menu')
        args.extend(options)
        for event in inputs:
            args.extend(['--input', event])
        subprocess.run(args, stdout=subprocess.DEVNULL, check=True)
        return samples(out, stereo)

    idle = capture('idle', 600)
    delay = 481 * rate // board_rate
    check_clip(idle, '000B.wav', delay)
    # The music loops after the intro at sample 2879, with period 267840.
    late = rate * 10
    position = (late - delay) * board_rate / rate - 267840
    check_clip(idle, '000B.wav', late, position)

    events = capture('settings', 230, '20,30,down1', '70,2,start1', '180,2,right1')
    fx_delay = 482 * rate // board_rate
    check_clip(events, '05B0.wav', frame_sample(20) + fx_delay, reference=idle)
    check_clip(events, '00B0.wav', frame_sample(70) + 496 * rate // board_rate, reference=idle)
    # The opening whoosh has ended here; the impact's longer tail still plays
    # over the original menu music on its own effects track.
    impact_sample = frame_sample(80) + 497 * rate // board_rate
    tail = frame_sample(104)
    check_clip(events, '0508.wav', tail, (tail-impact_sample)*board_rate/rate, reference=idle)
    check_clip(events, '05B0.wav', frame_sample(180) + fx_delay, reference=idle)
    for first, last in [(0, 20), (50, 70), (165, 180), (215, 230)]:
        a, b = frame_sample(first), frame_sample(last)
        assert events[a:b] == idle[a:b], (first, last)

    # Play prepares the board on the original tick. Once the door sounds finish,
    # selection audio matches the uninterrupted board sample for sample.
    play = capture('play', 180, '5,4,start1')
    board = capture('board', 180, '5,4,start1', menu=False)
    assert play[frame_sample(120):] == board[frame_sample(120):]

    # The board is paused on its fifth boot frame with the DCS reset handshake unfinished.
    # Spend 500 extra UI frames in Settings (an integral number of stereo samples), then
    # compare the same wrestler selection, match intro and fight with both adjustments applied.
    def match_inputs(start):
        return [f'{start + offset},4,{action}' for offset, action in
                [(0, 'start1'), (240, 'punch1'), (600, 'punch1'), (920, 'punch1'),
                 (985, 'right1'), (1050, 'kick1')]]

    end = ('--expect-gamestate', '4')
    through_settings = capture('after_settings', 1805,
                               '10,2,down1', '20,2,start1', '45,2,punch1', '75,2,right1', '95,2,down1',
                               '106,2,left1', '125,2,down1', '137,2,start1', '163,2,block1', '190,2,block1', '200,2,up1',
                               *match_inputs(505), options=end, stereo=True)
    arcade = capture('same_match', 1305, *match_inputs(5), menu=False, stereo=True,
                     options=('--adjust', '4', '14', '6', '--adjust', '4', '25', '2', *end))
    assert through_settings[2 * frame_sample(620):] == arcade[2 * frame_sample(120):]

    # A 250-frame pause spans an integral number of samples. The full stereo
    # mix should continue at exactly the next sample from the uninterrupted fight.
    baseline = capture('fight-continuous', 1305, *match_inputs(5), options=end, stereo=True)
    paused = capture('fight-paused', 1555, *match_inputs(5), '1110,2,pause', '1359,2,pause',
                     options=end, stereo=True)
    begin, after = 2 * frame_sample(1110), 2 * frame_sample(1360)
    assert not any(paused[begin:after])
    assert any(baseline[begin:]) and paused[after:] == baseline[begin:]

    # Change each mix control through Audio, then relaunch with the same player settings.
    audio_page = ['1,2,down1', '5,2,start1', '30,2,right1', '35,2,punch1']
    def mute_row(name, row):
        profile = Path(temp) / (name + '.cmos')
        inputs = audio_page + [f'{60 + 4*i},2,down1' for i in range(row)]
        inputs += [f'{72 + 4*i},2,left1' for i in range(10)]
        capture(name + '-edit', 120, *inputs, cmos=profile)
        return profile

    music_off = mute_row('music', 1)
    effects_off = mute_row('effects', 2)
    master_off = mute_row('master', 0)
    cursor = '60,2,down1'
    assert not any(capture('master-muted', 100, cursor, cmos=master_off))
    effects = capture('music-muted', 100, cursor, cmos=music_off)
    assert not any(effects[:frame_sample(60)])
    check_clip(effects, '05B0.wav', frame_sample(60) + fx_delay)
    assert capture('effects-muted', 100, cursor, cmos=effects_off) == idle[:frame_sample(100)]
    muted_match = capture('muted-match', 1305, *match_inputs(5), options=end, cmos=master_off)
    assert not any(muted_match)

    # Both groups remain independently audible after the menu player stops at Play.
    fight = slice(frame_sample(1000), None)
    music_only = capture('match-music', 1305, *match_inputs(5), options=end, cmos=effects_off)[fight]
    effects_only = capture('match-effects', 1305, *match_inputs(5), options=end, cmos=music_off)[fight]
    assert any(music_only) and any(effects_only) and music_only != effects_only

"""Offline replay audit for the experimental engine. Pass the path to wwf_engine."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


START, END = 1800, 2100
INPUTS = [
    '5,3,start1', '90,3,start2', '245,3,punch1+punch2', '345,3,punch1+punch2',
    '1600,12,right1+left2', '1760,5,kick1',
    '1830,6,block1', '1850,8,punch2', '1910,5,kick1+block2', '2010,4,punch1+kick2',
]
REMOTE = '1800,6,left2+punch2'


def audit(engine, directory, replay):
    def run(name, *options, remote=True, end=END):
        args = [str(engine), '--main-menu', '--cmos', '', '--headless', str(end),
                '--expect-gamestate', '4', '--watch', 'PSTATUS', '--watch', 'royal_rumble',
                '--trace', name + '.trace', '--sound-log', name + '.sound', *options]
        for event in INPUTS + ([REMOTE] if remote else []):
            args += ['--input', event]
        result = subprocess.run(args, cwd=directory, text=True, capture_output=True)
        if result.returncode:
            raise RuntimeError(result.stderr + result.stdout[-1500:])
        for symbol, value in [('PSTATUS', 3), ('royal_rumble', 0)]:
            matches = re.findall(rf'^watch {symbol} frame \d+ = 0x(\w+)', result.stdout, re.M)
            assert matches and int(matches[-1], 16) & 0xffff == value, (name, symbol, matches[-1:])
        return dict(line.split() for line in (directory / (name + '.trace')).read_text().splitlines())

    reference = run('reference', '--snapshot', str(START), 'start.state', '--save-state', str(END-1), 'end.state')
    repeat = run('repeat', '--save-state', str(END-1), 'repeat.state')
    assert len(reference) == END and repeat == reference
    assert (directory / 'end.state').read_bytes() == (directory / 'repeat.state').read_bytes()
    restore = ['--start-state', str(START), 'start.state']
    wrong = run('predicted', *restore, remote=False, end=START+6)
    differences = [int(frame) for frame, value in wrong.items() if reference[frame] != value]
    assert differences, 'The missing remote input must affect the simulated fight'
    corrected = run('corrected', *restore, '--save-state', str(END-1), 'corrected.state')
    assert len(corrected) == END-START and all(reference[f] == h for f, h in corrected.items())
    assert (directory / 'end.state').read_bytes() == (directory / 'corrected.state').read_bytes()
    first_sound = (directory / 'reference.sound').read_text().splitlines()
    sounds = [line for line in first_sound if int(line.split()[0]) >= START]
    assert sounds and sounds == (directory / 'corrected.sound').read_text().splitlines()
    print(f'{len(reference)} matching frames, first prediction divergence {differences[0]}, '
          f'{len(corrected)} corrected frames, {len(sounds)} matching sound events, '
          f'snapshot {(directory / "start.state").stat().st_size} bytes', flush=True)
    if replay:
        images = Path(__file__).resolve().parents[4] / 'third_party/orig/IMG'
        subprocess.run([str(replay), os.path.relpath(images, directory), reference[str(START+5)]],
                       cwd=directory, check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('engine', type=Path)
    parser.add_argument('--replay', type=Path)
    args = parser.parse_args()
    engine = args.engine.resolve()
    with tempfile.TemporaryDirectory(dir=engine.parent) as folder:
        audit(engine, Path(folder), args.replay.resolve() if args.replay else None)

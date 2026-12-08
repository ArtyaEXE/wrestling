"""Pause a live match in each mode and compare full board snapshots."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile


engine = Path(sys.argv[1]).resolve()
solo = [(5, 'start1'), (245, 'punch1')]
duo = [(5, 'start1'), (90, 'start2'), (245, 'punch1+punch2')]
modes = [solo, solo + [(305, 'down1')], solo + [(305, 'down1'), (315, 'down1')],
         duo, duo + [(305, 'down1+down2')]]


(engine.parent / 'test_tmp').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as temp:
    folder = Path(temp)

    def run(frames, state, events, *options):
        args = [str(engine), '--main-menu', '--headless', str(frames), '--cmos', '',
                '--expect-gamestate', str(state), *options]
        for frame, action in events:
            args.extend(['--input', f'{frame},2,{action}'])
        return subprocess.check_output(args, cwd=folder, text=True)

    def data(name):
        return (folder / name).read_bytes()

    for events in modes:
        choices = events + [(345, 'punch1+punch2' if events[:3] == duo else 'punch1')]
        run(1202, 4, choices + [(1100, 'pause'), (1160, 'kick1+right2')],
            '--snapshot', '1100', 'before', '--save-state', '1201', 'during')
        assert data('before') == data('during')

    # Resume by Esc and by menu confirmation. Menu controls held across the
    # transition must not reach a wrestler, including P2's confirm button.
    restore = ['--start-state', '1100', 'before']
    run(1141, 4, [], *restore, '--save-state', '1140', 'uninterrupted')
    for key in ['pause', 'punch2']:
        run(1182, 4, [(1100, 'pause'), (1140, key)], *restore, '--save-state', '1181', 'resumed')
        assert data('resumed') == data('uninterrupted')

    # Both players return to the grid and can pick fresh wrestlers and start a match.
    reselect = [(1100, 'pause'), (1110, 'down2'), (1120, 'punch2')]
    report = run(1350, 2, reselect, *restore, '--watch', 'PSTATUS')
    masks = re.findall(r'^watch PSTATUS frame \d+ = 0x([0-9a-fA-F]+)', report, re.M)
    assert int(masks[-1], 16) & 3 == 3
    run(2100, 4, reselect + [(1380, 'punch1+punch2'), (1490, 'punch1+punch2')], *restore)

    # Returning home works even after navigating with player two. Play starts a new solo session.
    home = [(1100, 'pause'), (1110, 'up2'), (1120, 'start2')]
    run(1140, 1, home, *restore)
    report = run(1350, 2, home + [(1180, 'start1')], *restore, '--watch', 'PSTATUS')
    assert int(re.findall(r'^watch PSTATUS frame \d+ = 0x(\w+)', report, re.M)[-1], 16) & 3 == 1

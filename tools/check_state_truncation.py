"""A truncated FWM3 snapshot must be rejected before it can touch the machine; the complete one must load.

python tools/check_state_truncation.py PLAYER WORK
"""
import argparse
import os
from pathlib import Path
import subprocess


def run(exe, args):
    return subprocess.run([exe] + args, capture_output=True, text=True, errors='replace')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('player')
    parser.add_argument('work')
    args = parser.parse_args()
    os.makedirs(args.work, exist_ok=True)
    state = os.path.join(args.work, 'trunc_saved.state')
    cmos = os.path.join(args.work, 'trunc_saved.cmos')
    for path in (state, cmos):
        if os.path.exists(path):
            os.remove(path)
    saved = run(args.player, ['--headless', '400', '--input', '300,5,start1', '--save-state', '350', state,
                              '--cmos', cmos])
    if saved.returncode != 0 or not os.path.exists(state):
        print(f'the player could not save a state: {saved.returncode} {saved.stderr.strip()[-300:]}')
        return 1
    data = open(state, 'rb').read()
    if len(data) < 400:
        print(f'the saved state is too short: {len(data)}')
        return 1
    # The complete file loads.
    loaded = run(args.player, ['--headless', '360', '--start-state', '350', state, '--cmos', cmos + '.load'])
    if loaded.returncode != 0:
        print(f'the complete state did not load: {loaded.returncode} {loaded.stderr.strip()[-300:]}')
        return 1
    # Truncated anywhere inside the register array (magic 4 + 32 * 4 bytes) or at fixed fields after it
    # must be rejected, not partly applied.
    cuts = [4, 40, 68, 130, 132 + 2, 132 + 4 + 2, len(data) // 2, len(data) - 1]
    for cut in cuts:
        truncated = os.path.join(args.work, f'trunc_{cut}.state')
        with open(truncated, 'wb') as f:
            f.write(data[:cut])
        result = run(args.player, ['--headless', '360', '--start-state', '350', truncated,
                                   '--cmos', cmos + f'.{cut}'])
        if result.returncode == 0:
            print(f'a snapshot truncated at {cut} bytes was accepted')
            return 1

    # The rejected quick-load must also leave the current profile intact. The booted control and the
    # quick-load case start with identical CMOS that differs from the snapshot's in an unused byte.
    initial_profile = bytearray(Path(cmos).read_bytes())
    snapshot_marker = initial_profile[-1]
    initial_profile[-1] ^= 0x5a
    control_profile = Path(args.work) / 'control.cmos'
    live_profile = Path(args.work) / 'live.cmos'
    for profile in (control_profile, live_profile):
        profile.write_bytes(initial_profile)
    control = run(args.player, ['--headless', '150', '--cmos', str(control_profile)])
    bad_tail = str(Path(args.work) / f'trunc_{len(data) - 1}.state')
    live = run(args.player, ['--headless', '150', '--cmos', str(live_profile), '--load-at', '149', bad_tail])
    if control.returncode != 0 or control_profile.read_bytes()[-1] == snapshot_marker:
        print('the control run did not produce a profile distinguishable from the snapshot')
        return 1
    if live.returncode == 0 or 'load-at 149: failed' not in live.stdout or live_profile.read_bytes() != control_profile.read_bytes():
        print('the rejected quick-load changed the live profile or was accepted')
        return 1
    print(f'truncated snapshots rejected ({len(cuts)} cuts); quick-load preserved the profile; complete snapshot loads')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

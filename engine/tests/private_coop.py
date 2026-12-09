"""Drive two experimental game processes through a private co-op lobby on loopback."""
import argparse
from pathlib import Path
import re
import secrets
import struct
import subprocess
import tempfile
import threading
import time

parser = argparse.ArgumentParser()
parser.add_argument('host', type=Path)
parser.add_argument('guest', type=Path, nargs='?')
parser.add_argument('--relay', action='store_true')
parser.add_argument('--partner', action='store_true')
parser.add_argument('--partner-in-profile', action='store_true', help='set up the pair in the working directory, as a launcher profile')
parser.add_argument('--trios', action='store_true')
parser.add_argument('--rematch', choices=('win', 'loss'))
parser.add_argument('--min-delay-frames', type=int, default=0)
parser.add_argument('--trios-keep', action='store_true')
options = parser.parse_args()
if options.partner_in_profile and not options.partner:
    parser.error('--partner-in-profile requires --partner')
host_exe = options.host.resolve()
guest_exe = (options.guest or options.host).resolve()
# ADJUSTORG + ADJDIFF * four CMOS bytes + offset of the least significant byte.
difficulty = '0x014043B0'

def inspect_trios(directory, role, log):
    ram = (directory / (role + '.ram')).read_bytes()
    fighters = []
    snapshot = 1448 if options.rematch == 'loss' else 1330
    for slot in range(6):
        changes = re.findall(rf'^watch process_ptrs\+{slot*32} frame (\d+) = 0x(\w+)', log, re.M)
        address = next(int(v,16) for f,v in reversed(changes) if int(f) <= snapshot)
        assert 0x01000000 <= address < 0x01400000
        # PLYR.EQU: PLYRNUM, WRESTLERNUM, PLYR_TYPE and PLYR_SIDE are adjacent words.
        base = (address - 0x01000000) // 8
        number, character, kind, side = struct.unpack_from('<4H', ram, base + 0x580//8)
        assert (number, kind, side) == (slot, int(slot >= 2), int(2 <= slot <= 4))
        closest, = struct.unpack_from('<H', ram, base + 0x3a0//8)
        assert closest in ((0, 1, 5) if side else (2, 3, 4)), (slot, closest)
        fighters.append(character)
        if options.rematch == 'loss' and slot == 5:
            # PLYRMODE (PLYR.EQU). A defeated ally stays down with the enemy queue intact.
            mode, = struct.unpack_from('<H', ram, base + 0x5C0//8)
            assert mode == 9, mode
    assert len(set(fighters)) == 6, fighters


def inspect_duo(directory, role, log):
    ram = (directory / (role + '.ram')).read_bytes()
    fighters = []
    for slot in range(4):
        changes = re.findall(rf'^watch process_ptrs\+{slot*32} frame (\d+) = 0x(\w+)', log, re.M)
        address = next(int(v, 16) for f, v in reversed(changes) if int(f) <= 1330)
        assert 0x01000000 <= address < 0x01400000, (slot, hex(address))
        base = (address - 0x01000000) // 8
        number, character, kind, side = struct.unpack_from('<4H', ram, base + 0x580 // 8)
        assert (number, kind, side) == (slot, 0 if slot < 2 else 1, 0 if slot < 2 else 1), (slot, number, kind, side)
        closest, = struct.unpack_from('<H', ram, base + 0x3a0 // 8)
        assert closest in ((2, 3) if slot < 2 else (0, 1)), (slot, closest)
        fighters.append(character)
    for slot in (4, 5):
        changes = re.findall(rf'^watch process_ptrs\+{slot*32} frame (\d+) = 0x(\w+)', log, re.M)
        assert not [v for f, v in changes if int(f) <= 1330 and int(v, 16) != 0], changes
    assert len(set(fighters)) == 4, fighters


def pair(directory, disconnect):
    clear_queue = options.trios and not options.rematch
    frames = 5500 if options.rematch else (6000 if options.relay else 4800) if clear_queue else 1700

    def args(role, frames):
        events = (['146,3,down1', '245,3,punch1', '350,3,right1', '390,3,start1'] if role == 'host' else
                  ['170,3,down1', '245,3,punch1', '305,3,left1', '320,3,start1'])
        result = [str(host_exe if role == 'host' else guest_exe), '--cmos', '', '--headless', str(frames),
                  '--trace', role + '.trace']
        if options.trios:
            if role == 'host':
                events += ['360,3,down1', '370,3,right1']
            if not disconnect:
                result += ['--dump-ram', '1448' if options.rematch == 'loss' else '1330', role + '.ram', '--watch', 'NUM_OPPS',
                           '--watch', 'wrestler_count', '--watch', 'FINAL_PTR']
                for slot in range(6):
                    result += ['--watch', f'process_ptrs+{slot*32}']
                if options.rematch == 'loss':
                    result += ['--poke', '700', 'life_data+320', '0x00010001']
                    result += ['--watch', 'life_data+320']
        if clear_queue:
            # Shorten health pools only. The existing AI must land hits, exhaust all
            # eight opponents and earn victory through the game's result ceremony.
            for slot in (2, 3, 4):
                result += ['--poke-every', '1370', '16', f'life_data+{slot*64}', '0x00010001']
            for slot in (0, 5):
                result += ['--poke-every', '1370', '32', f'life_data+{slot*64}', '0x00a300a3']
        if options.rematch:
            # End the fight through the arcade timer. Royal Rumble awards a timeout
            # to the CPU. Set the human win flag before the result ceremony for victory.
            result += ['--poke', '1450', 'match_time', '0']
            if options.rematch == 'win':
                result += ['--poke', '1960', 'p1winstreak', '1']
            if role == 'host':
                events += ['5050,3,left1', '5080,3,start1']
                if options.trios and not options.trios_keep:
                    events += ['5056,3,down1', '5068,3,left1']
        elif not clear_queue:
            events.append('1480,8,block1' if role == 'host' else '1530,5,kick1')
        for event in events:
            result.extend(['--input', event])
        if not disconnect:
            if not options.trios:
                result += ['--dump-ram', '1330', role + '.ram']
            for slot in range(6):
                result += ['--watch', f'process_ptrs+{slot*32}']
            if not clear_queue:
                result += ['--expect-gamestate', '4']
            result += ['--watch', 'PSTATUS', '--watch', 'royal_rumble',
                       '--watch', 'index1', '--watch', 'index2', '--watch', 'GAMSTATE', '--watch', difficulty,
                       '--shot', '372', role + '-difficulty.bmp', '--shot', str(frames - 100), role + '.bmp']
        return result

    host_mode = '--coop-partner' if options.partner else '--coop-host' if options.relay else '--coop-lan-host'
    with subprocess.Popen(args('host', frames) + [host_mode], cwd=directory, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True) as host:
        host_lines, greeting = [], []
        def drain():
            for line in host.stdout:
                host_lines.append(line)
                if not greeting and (line.startswith('invite ') or line.strip() == 'waiting for partner'):
                    greeting.append(line)
        reader = threading.Thread(target=drain, daemon=True)
        reader.start()
        try:
            deadline = time.time() + 15
            while not greeting and time.time() < deadline and host.poll() is None:
                time.sleep(0.05)
            assert greeting, ''.join(host_lines[-5:])
            if options.partner:
                connect = ['--coop-partner']
            else:
                invite = greeting[0]
                pattern = r'invite [1-9]\d{8}\s*' if options.relay else r'invite [\d.]+:\d{6}\s*'
                assert re.fullmatch(pattern, invite), (invite, host.returncode)
                code = invite.strip().split()[1].split(':')[-1]
                target = code if options.relay else '127.0.0.1:'+code
                connect = ['--coop-join', target]
            if not disconnect and not options.rematch and not options.partner:
                wrong = target[:-1] + ('1' if target[-1] == '0' else '0')
                rejected = subprocess.run([str(guest_exe), '--coop-join', wrong, '--headless', '1',
                                           '--cmos', ''], cwd=directory, capture_output=True, text=True, timeout=15)
                expected = 'ROOM NOT FOUND' if options.relay else 'CHECK INVITE AND BUILD'
                assert rejected.returncode and expected in rejected.stderr, rejected.stderr
            guest = subprocess.run(args('guest', 50 if disconnect else frames) + connect,
                                   cwd=directory, capture_output=True, text=True, timeout=150)
            host.wait(timeout=18)
            reader.join(timeout=5)
            host_log = ''.join(host_lines)
            assert guest.returncode == 0, (guest.stderr, host.returncode, host_log[-1600:])
            if disconnect:
                assert host.returncode and 'PLAYER DISCONNECTED' in host_log, host_log[-500:]
                return
            diagnostic = [line for line in host_log.splitlines() if 'Co-op frame' in line or 'Lobby:' in line]
            assert host.returncode == 0, (diagnostic, host_log[-500:])
            if options.relay:
                measured = re.search(r'input delay (\d+) frames', host_log)
                assert measured and max(3, options.min_delay_frames) <= int(measured[1]) <= 12, host_log[-500:]
            for role, log in [('host', host_log), ('guest', guest.stdout)]:
                if not options.trios and not options.rematch:
                    inspect_duo(directory, role, log)
                if options.trios:
                    inspect_trios(directory, role, log)
                    if options.rematch:
                        opps = re.findall(r'^watch NUM_OPPS frame \d+ = 0x(\w+)', log, re.M)
                        assert int(opps[-1],16) & 65535 == (3 if options.trios_keep else 2), opps
                    if options.rematch == 'loss':
                        health = [int(v, 16) & 0xFFFF for v in re.findall(r'^watch life_data\+320 frame \d+ = 0x(\w+)', log, re.M)]
                        assert 0 in health, health  # the ally took the finishing hit
                        for key in ('wrestler_count', 'FINAL_PTR'):
                            changes = re.findall(rf'^watch {key} frame (\d+) = 0x(\w+)', log, re.M)
                            assert len([1 for f,_ in changes if 600 < int(f) <= 1448]) == 0, changes
                if clear_queue:
                    counts = [int(v,16) & 65535 for v in re.findall(r'^watch wrestler_count frame \d+ = 0x(\w+)',log,re.M)]
                    assert counts == [0, *range(8,-1,-1)], counts
                    states = [(int(f), int(v,16) & 65535) for f, v in re.findall(r'^watch GAMSTATE frame (\d+) = 0x(\w+)', log, re.M)]
                    victory = next(f for f, state in states if state == 6)
                    assert any(f > victory and state in (1, 2) for f, state in states), states
                    queue = [int(v,16) for v in re.findall(r'^watch FINAL_PTR frame \d+ = 0x(\w+)',log,re.M)]
                    if queue and queue[-1] == 0:
                        queue.pop()  # the game over clears the pointer after the last elimination
                    assert queue[1:] == [queue[1]+8*i for i in range(6)], queue
                p1, p2, level = (6, 1, 5) if options.rematch else (2, 3, 6)
                states = [(int(f), int(v, 16) & 65535) for f, v in
                          re.findall(r'^watch GAMSTATE frame (\d+) = 0x(\w+)', log, re.M)]
                victory = next((f for f, state in states if state == 6), None)
                for key, expected in [('PSTATUS', 3), ('royal_rumble', 1), ('index1', p1), ('index2', p2), (difficulty, level)]:
                    values = [(int(f), int(v, 16) & 65535) for f, v in
                              re.findall(rf'^watch {key} frame (\d+) = 0x(\w+)', log, re.M)]
                    # The clear-queue run ends in the lobby's new selection: the match's values are the
                    # ones up to the victory; the rematch/2x2 runs are read at the last change.
                    chosen = [v for f, v in values if clear_queue and victory is not None and f <= victory] or [v for _, v in values]
                    assert chosen and chosen[-1] == expected, (key, values[-3:])
                states = [(int(f), int(v, 16) & 65535) for f, v in
                          re.findall(r'^watch GAMSTATE frame (\d+) = 0x(\w+)', log, re.M)]
                assert next(f for f, state in states if state == 4) > 390, states
                if options.rematch:
                    assert any(1450 < f < 4900 and state == 2 for f, state in states), states
                    assert any(state == 6 for _, state in states) == (options.rematch == 'win'), states
                    assert any(f > 5080 and state == 4 for f, state in states), states
                    assert re.findall(rf'^watch {difficulty} frame \d+ = 0x(\w+)', log, re.M) == [
                        '00000005', '00000006', '00000005']
            trace = (directory/'host.trace').read_bytes()
            assert len(trace.splitlines()) == frames and trace == (directory/'guest.trace').read_bytes()
            assert (directory/'host-difficulty.bmp').read_bytes() == (directory/'guest-difficulty.bmp').read_bytes()
            assert (directory/'host.bmp').read_bytes() == (directory/'guest.bmp').read_bytes()
        finally:
            if host.poll() is None:
                host.kill()


with tempfile.TemporaryDirectory(dir=host_exe.parent) as temp:
    directory = Path(temp)
    if options.partner_in_profile:
        room = secrets.randbelow(900_000_000) + 100_000_000
        key = secrets.randbelow((1 << 64) - 1) + 1
        (directory / 'coop-partner.txt').write_text(f'{room} {key:016x}\n', encoding='ascii')
    for disconnect in ((False,) if options.rematch else (False, True)):
        pair(directory, disconnect)
if options.trios and not options.rematch:
    print('Private co-op trios: six wrestlers, enemy targeting, five replacements, eight eliminations and victory on both clients')
elif options.trios_keep:
    print('Private co-op: the rematch keeps 3x3 in the same room')
elif options.rematch:
    print(f'Private co-op: {options.rematch}, fresh fighters and new difficulty in the same room, 5500 matching frames')
elif options.partner:
    print('Private co-op: automatic partner pairing, 1700 matching frames, disconnect detected')
else:
    print('Private co-op: wrong invite rejected, host selected difficulty, 1700 matching frames, disconnect detected')

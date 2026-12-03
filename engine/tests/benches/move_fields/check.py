"""Check the field recognizer boundaries and execute each specialized entry against the reference."""
from collections import Counter
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'xlat'))
from xmoves import K, wrestler_field_action


def check_recognizer():
    flags = {(0x660, 0x200): 'mode', (0x780, 0x10): 'control'}
    velocities = {0x2d0: 'x', 0x310: 'z'}
    ret = (K['RETS'], 0, 0, 0, 0, 0)
    load = (K['LD'], 1, 13, 0, 0x660, 0)
    store = (K['ST'], 1, 13, 0, 0x660, 0)
    put = (K['ST'], 0, 13, 1, 0x310, 0)
    immediate = (K['MOVI'], 0, 0, 0, 0xfffb0000, 0)
    bodies = [[load, (K[k], 1, 0, 0, 0x200, 0), store, ret] for k in ('ORI', 'ANDNI')]
    bodies.append([immediate, put, ret])
    for body in bodies:
        assert wrestler_field_action(body, flags, velocities)
        assert wrestler_field_action(body[:-1], flags, velocities) is None
        assert wrestler_field_action([*body[:-1], immediate, ret], flags, velocities) is None
        # Change the store independently of its input: scratch register, wrestler base, field width or field.
        for index, delta in [(1, 1), (2, -1), (3, 1), (4, 16)]:
            changed = list(body[-2])
            changed[index] = (changed[index] + delta) % 2 if index == 3 else changed[index] + delta
            assert wrestler_field_action([*body[:-2], tuple(changed), ret], flags, velocities) is None
    for load, modify, store, ret in bodies[:2]:
        for index, replacement in [(0, K['XORI']), (1, 14), (4, 0x10)]:
            changed = list(modify)
            changed[index] = replacement
            assert wrestler_field_action([load, tuple(changed), store, ret], flags, velocities) is None


def main():
    check_recognizer()
    source = Path(sys.argv[1]).read_text(encoding='utf8')
    table = re.search(r'const Prog kProgs\[\] = \{(.*?)\};', source, re.S)[1]
    records = re.findall(r'\{0x([0-9A-F]+)u, \d+, 0, 0, true, -1, (change_move_flag|set_move_velocity)<([^>]+)>\}', table)
    counts = Counter('velocity' if name == 'set_move_velocity' else args.split('::')[-1]
                     for _, name, args in records)
    if counts != {'set': 29, 'clear': 9, 'velocity': 19}:
        raise ValueError(f'unexpected generated field actions: {counts}')
    subprocess.run([sys.argv[2], *(addr for addr, _, _ in records)], check=True)


if __name__ == '__main__':
    main()

"""How much each file of engine/src/game leans on the machine (PLAN-6.3 stage 1): memory accesses (rd_*/wr_*/
gsp_ld/gsp_st/gsp_rd/gsp_wr), register uses (r[A..]/r[B..]), calls through the machine (call(c, ...)), direct calls
that push a machine return (call_cpp<...>), process sleeps (sleep(c, ...)) and native entries registered.

    python tools/machine_deps.py [--tsv FILE]
"""
import argparse
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PATTERNS = {
    'memory': r'\b(?:rd_word|rd_long|wr_word|wr_long|gsp_ld|gsp_st|gsp_rd|gsp_wr)\s*\(',
    'registers': r'\br\[(?:A\d+|B\d+|B0\s*\+\s*\d+|SP)\]|c->r\[',
    'call': r'\bcall\s*\(\s*c\b',
    'call_cpp': r'\bcall_cpp\s*<',
    'sleep': r'\bsleep\s*\(\s*c\b',
    'entries': r'gsp_native_register\s*\(|\{\s*"[^"]+",\s*[\w<>:,\s]+\}',
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tsv', type=Path, default=ROOT / 'build' / 'machine_deps.tsv')
    args = parser.parse_args()
    rows = []
    for path in sorted((ROOT / 'engine' / 'src' / 'game').glob('*.cpp')):
        text = path.read_text(encoding='utf-8', errors='replace')
        counts = {k: len(re.findall(p, text)) for k, p in PATTERNS.items()}
        rows.append((path.name, len(text.splitlines()), counts))
    keys = list(PATTERNS)
    with args.tsv.open('w', encoding='utf-8', newline='\n') as out:
        print('file\tlines\t' + '\t'.join(keys), file=out)
        for name, lines, c in rows:
            print(name, lines, *(c[k] for k in keys), sep='\t', file=out)
    total = {k: sum(c[k] for _, _, c in rows) for k in keys}
    print(f'{len(rows)} files, {sum(r[1] for r in rows)} lines;', ', '.join(f'{k} {v}' for k, v in total.items()))
    print('heaviest by memory + registers:')
    for name, lines, c in sorted(rows, key=lambda r: -(r[2]['memory'] + r[2]['registers']))[:15]:
        print(f'  {name:32} {lines:5} lines  memory {c["memory"]:4}  registers {c["registers"]:5}  call {c["call"]:3}  '
              f'sleep {c["sleep"]:3}')


if __name__ == '__main__':
    main()

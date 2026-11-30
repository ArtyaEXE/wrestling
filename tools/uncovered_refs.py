"""For each routine of build/uncovered/uncovered.tsv: how many times its name is referenced in the original's sources
outside its own definition (0 = no caller in the code: dead, unless reached through a table by address)."""
import collections
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
words = collections.Counter()
defs = collections.Counter()
for src in (ROOT / 'third_party/orig').glob('*.ASM'):
    for line in src.read_text(encoding='latin1').splitlines():
        code = line.split(';')[0]
        if code.startswith('*'):
            continue
        m = re.match(r'^\s*(?:SUBRP?\s+)?([\w#$?]+)\s*:?\s*$', code)
        label_def = None
        if re.match(r'^[\w#$?]', code):
            label_def = re.match(r'^([\w#$?]+)', code)[1]
        elif re.match(r'^\s*SUBRP?\s+', code, re.I):
            label_def = re.match(r'^\s*SUBRP?\s+([\w#$?]+)', code, re.I)[1]
        for w in re.findall(r'[A-Za-z_#$?][\w#$?]*', code):
            words[w.lower()] += 1
        if label_def:
            defs[label_def.lower()] += 1
rows = [l.split('\t') for l in (ROOT / 'build/uncovered/uncovered.tsv').read_text(encoding='utf-8').splitlines()[1:]]
out = []
for module, routine, never, blocks, first in rows:
    name = routine.split('#')[-1].lower()
    refs = words[name] - defs[name] - (1 if routine.lower() in ('',) else 0)
    out.append((module, routine, int(never), int(blocks), first, refs))
with (ROOT / 'build/uncovered/uncovered_refs.tsv').open('w', encoding='utf-8', newline='\n') as f:
    print('module\troutine\tnever_run\tblocks\tfirst\trefs', file=f)
    for r in out:
        print(*r, sep='\t', file=f)
whole = [r for r in out if r[2] == r[3]]
dead = [r for r in whole if r[5] <= 0]
print('routines with never-run blocks', len(out), '| wholly never run', len(whole), '| of these unreferenced', len(dead),
      'blocks', sum(r[2] for r in dead))
by = collections.Counter()
for r in dead:
    by[r[0]] += r[2]
print('unreferenced never-run blocks by module:', dict(by.most_common()))

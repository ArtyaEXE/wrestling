"""Fast checks of the native code, instead of the full ctest run after every change.

    python tools/fastcheck.py [--scenarios A,B,...] [--affected TEXT] [-j N]
    python tools/fastcheck.py --corrupt FILE NAME [NAME...] [--affected TEXT] [-j N]

The scenarios and their commands come from ctest (build/engine), as the tests run them. The original runs (no native
code) depend only on the core, not on src/native: each is run once and cached (build/orig_cache, keyed by the core's
sources and the command); a native run is then checked against the cached trace frame by frame (--compare-trace:
it stops at the first difference) and its final state against the cached one.

  --affected TEXT  only the scenarios whose last native report (build/engine/test_tmp/*.report) shows a probe or
                   native entry with TEXT that ran
  --game          compare the game's state (--trace-game: RAM without stacks and the DMA queue, picture, sound,
                   CMOS) instead of the whole machine: for native code that does the original's work its own way
  --from FRAME     the native runs start from the original's state at FRAME (saved once into the cache): no boot
                   and attract - for checks of code that runs in the matches (corruptions, quick checks); a
                   milestone's full check starts at 0
  --exe PATH       the native runs with another engine build (the originals stay the cached ones)
  --xlat-original  with --exe: run the original command (no native code) on that build instead, against the cache
  --corrupt        each corruption of tools/corruptions.py's list for FILE (NAME...) applied in turn: build,
                   the scenarios shortest first in waves of N, stopping at the first one that differs (caught);
                   the file is restored after each. An entry's optional 4th item is a probe's text: only the
                   scenarios whose last report shows it ran are tried (the others cannot catch it).
Exit 0 when every check passed (with --corrupt: every corruption caught).
"""
import concurrent.futures
import filecmp
import glob
import hashlib
import os
import re
import shlex
import shutil
import subprocess
import sys
import threading
import time

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
BUILD = os.path.join(ROOT, 'build', 'engine')
CACHE = os.path.join(ROOT, 'build', 'orig_cache')
WORK = os.path.join(ROOT, 'build', 'fastcheck')
CTEST = (r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions'
         r'\Microsoft\CMake\CMake\bin\ctest.exe')


def ctest_commands():
    """scenario -> {'original': argv, 'native': argv, 'frames': n} from ctest -N -V."""
    r = subprocess.run([CTEST, '-N', '-V', '-R', r'^natives_.*_(original|native)$'], cwd=BUILD, capture_output=True,
                       text=True, errors='replace')
    # "NNN: Test command: ..." comes before "  Test #NNN: name": joined by the test number
    names, commands = {}, {}
    for line in r.stdout.splitlines():
        m = re.search(r'Test\s+#(\d+): natives_(\S+)_(original|native)$', line)
        if m:
            names[m.group(1)] = (m.group(2), m.group(3))
        m = re.match(r'\s*(\d+): Test command: (.*)$', line)
        if m and 'wwf_engine' in m.group(2):
            commands[m.group(1)] = m.group(2)
    out = {}
    for num, name in names.items():
        if num not in commands:
            continue
        line = commands[num]
        if True:
            args = [a.strip('"') for a in shlex.split(line.strip(), posix=False)]
            keep, i = [], 0
            while i < len(args):  # the outputs are ours to choose
                if args[i] == '--save-state':
                    i += 3
                    continue
                if args[i] in ('--trace', '--report', '--cmos', '--blit-report'):
                    i += 2
                    continue
                keep.append(args[i])
                i += 1
            d = out.setdefault(name[0], {})
            d[name[1]] = keep
            if '--headless' in keep:
                d['frames'] = int(keep[keep.index('--headless') + 1])
            name = None
    return {k: v for k, v in out.items() if 'original' in v and 'native' in v}


def core_key():
    """The sources the original runs depend on: the engine without src/native, its machine and our translator."""
    h = hashlib.sha1()
    pats = ['engine/src/*.cpp', 'engine/src/*.h', 'engine/src/*.c', 'engine/src/video/*', 'engine/src/audio/*',
            'engine/src/machine/**/*', 'tools/xlat/*.py', 'tools/xlat/*.txt', 'engine/CMakeLists.txt']
    for pat in pats:
        for f in sorted(glob.glob(os.path.join(ROOT, pat), recursive=True)):
            if os.path.isfile(f):
                h.update(f.replace(ROOT, '').encode())
                with open(f, 'rb') as fh:
                    h.update(fh.read())
    return h.hexdigest()[:16]


RUNNING = set()  # the engine processes running now (stop_at_first kills them once one differs)
ABORT = threading.Event()


def run(argv, cwd=BUILD):
    if ABORT.is_set():
        return -1, 'stopped'
    p = subprocess.Popen(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors='replace')
    RUNNING.add(p)
    try:
        _, err = p.communicate()
    finally:
        RUNNING.discard(p)
    return p.returncode, (err or '')[-400:]


def original(scn, cmd, key):
    """The cached original run of a scenario: (trace, state) paths, made now if not there."""
    argv = cmd['original'] + (['--trace-game'] if GAME else [])
    k = hashlib.sha1((key + ' '.join(argv)).encode()).hexdigest()[:16]
    d = os.path.join(CACHE, scn, k)
    trace, state = os.path.join(d, 'orig.trace'), os.path.join(d, 'orig.bin')
    snap = snapshot_of(trace, cmd)
    if os.path.exists(trace) and os.path.exists(state) and (not snap or os.path.exists(snap)):
        os.utime(d)  # used now: prune_cache keeps the recently used
        return trace, state, False
    os.makedirs(d, exist_ok=True)
    last = cmd['frames'] - 1
    extra = ['--snapshot', str(start_frame(cmd)), snap] if snap else []
    rc, err = run(argv + ['--cmos', os.path.join(d, 'orig.cmos'), '--trace', trace + '.tmp', '--save-state', str(last),
                          state + '.tmp'] + extra)
    if os.path.exists(os.path.join(d, 'orig.cmos')):
        os.remove(os.path.join(d, 'orig.cmos'))
    if rc != 0:
        raise RuntimeError(f'original run of {scn} failed: {err}')
    os.replace(trace + '.tmp', trace)
    os.replace(state + '.tmp', state)
    return trace, state, True


KEEP_CACHED = 2  # per scenario: the original runs of the last two builds of the core (now and the one before)


def prune_cache():
    """Every change of the core makes new original runs (another key); the older ones are removed: per scenario the
    KEEP_CACHED most recently used stay."""
    if not os.path.isdir(CACHE):
        return
    for scn in os.listdir(CACHE):
        d = os.path.join(CACHE, scn)
        if not os.path.isdir(d):
            continue
        runs = sorted((os.path.join(d, k) for k in os.listdir(d)), key=os.path.getmtime, reverse=True)
        for old in runs[KEEP_CACHED:]:
            shutil.rmtree(old, ignore_errors=True)


FROM = 0  # --from FRAME: the native runs start from the original's state at that frame (no boot and attract)


def start_frame(cmd):
    return min(FROM, cmd['frames'] - 2)


def snapshot_of(trace, cmd):
    """The original's state at --from's frame (next to its trace in the cache), or None."""
    return os.path.join(os.path.dirname(trace), f'snap{start_frame(cmd)}.state') if FROM > 0 else None


ORIGINAL_TOO = False  # --xlat-original: with --exe, the run without native code (all game code from the other build)
GAME = False  # --game: the game's state only (Core::game_hash)
EXE = None  # --exe: another engine build for the native runs


def native(scn, cmd, trace, state):
    """The native run against the original: (ok, message)."""
    d = os.path.join(WORK, scn)
    os.makedirs(d, exist_ok=True)
    cmos, mine = os.path.join(d, 'native.cmos'), os.path.join(d, 'native.bin')
    for f in (cmos, mine):
        if os.path.exists(f):
            os.remove(f)
    last = cmd['frames'] - 1
    t0 = time.time()
    argv = list(cmd['original' if ORIGINAL_TOO else 'native']) + (['--trace-game'] if GAME else [])
    if EXE:
        argv[0] = EXE
    snap = snapshot_of(trace, cmd)
    rc, err = run(argv + ['--cmos', cmos, '--compare-trace', trace, '--save-state', str(last), mine,
                                   '--report', os.path.join(BUILD, 'test_tmp', scn + '.report')] +
                  (['--start-state', str(start_frame(cmd)), snap] if snap else []))
    dt = time.time() - t0
    if rc != 3 and (rc == -1 or ABORT.is_set()):  # killed: another scenario already differs
        return None, 'stopped'
    if rc == 3:
        m = re.search(r'at frame (\d+)', err)
        return False, f'differs at frame {m.group(1) if m else "?"} ({dt:.0f} s)'
    if rc != 0:
        return False, f'failed (exit {rc}): {err.strip()[-200:]}'
    if not EXE and not GAME and not filecmp.cmp(state, mine, shallow=False):  # another build: its own state format
        return False, f'final state differs ({dt:.0f} s)'
    return True, f'ok ({dt:.0f} s)'


def check(scns, cmds, jobs, stop_at_first=False):
    """Original (cached) + native for each scenario, `jobs` at a time; with stop_at_first, the first one that differs
    stops the others (killed, not reported). Returns [(scn, ok, msg)]."""
    key = core_key()
    prune_cache()
    results = []

    def one(scn):
        if ABORT.is_set():
            return scn, None, 'stopped'
        try:
            trace, state, made = original(scn, cmds[scn], key)
        except RuntimeError:
            if ABORT.is_set():  # killed while the original was being made (not cached: made again next time)
                return scn, None, 'stopped'
            raise
        ok, msg = native(scn, cmds[scn], trace, state)
        return scn, ok, msg + (' [original run made]' if made else '')

    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        if not stop_at_first:
            for r in ex.map(one, scns):
                print(f'  {r[0]:24s} {"ok  " if r[1] else "FAIL"} {r[2]}', flush=True)
                results.append(r)
        else:
            ABORT.clear()
            futures = [ex.submit(one, scn) for scn in scns]  # shortest first: they start first
            try:
                for f in concurrent.futures.as_completed(futures):
                    r = f.result()
                    if r[1] is None:
                        continue
                    print(f'  {r[0]:24s} {"ok  " if r[1] else "DIFF"} {r[2]}', flush=True)
                    results.append(r)
                    if not r[1]:
                        ABORT.set()
                        for p in list(RUNNING):
                            p.kill()
            finally:
                ABORT.clear()
    return results


def affected(text):
    out = []
    for p in glob.glob(os.path.join(BUILD, 'test_tmp', '*.report')):
        scn = os.path.basename(p)[:-len('.report')]
        for line in open(p, encoding='utf-8', errors='replace'):
            if text not in line:
                continue
            m = re.search(r'\bran\s+(\d+)', line) if line.startswith('native') else re.search(r'(\d+)\s*(?:<-.*)?$', line)
            if m and int(m.group(1)) > 0:
                out.append(scn)
                break
    return out


VCVARS = (r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build'
          r'\vcvars64.bat')
NINJA_DIR = (r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions'
             r'\Microsoft\CMake\Ninja')
_build_env = None


def build():
    """The engine rebuilt by ninja in the compiler's environment, read once from vcvars (ninja reruns cmake itself
    when the CMake files change). The first build goes through tools/build_engine.cmd (configure, SDL2.dll)."""
    global _build_env
    if _build_env is None:
        r = subprocess.run(['cmd', '/c', os.path.join(ROOT, 'tools', 'build_engine.cmd'), 'notest'], cwd=ROOT,
                           capture_output=True, text=True, errors='replace')
        if r.returncode != 0:
            return False, r.stdout[-600:]
        env = subprocess.run(f'"{VCVARS}" >nul && set', shell=True, capture_output=True, text=True, errors='replace')
        _build_env = dict(line.split('=', 1) for line in env.stdout.splitlines() if '=' in line)
        return True, r.stdout[-600:]
    r = subprocess.run([os.path.join(NINJA_DIR, 'ninja.exe'), '-C', BUILD, 'wwf_engine'], env=_build_env,
                       capture_output=True, text=True, errors='replace')
    return r.returncode == 0, r.stdout[-600:]


def main(argv):
    global EXE, ORIGINAL_TOO, GAME, FROM
    jobs = 8
    ORIGINAL_TOO = '--xlat-original' in argv
    GAME = '--game' in argv
    if '--from' in argv:
        FROM = int(argv[argv.index('--from') + 1])
    if '--exe' in argv:
        EXE = os.path.abspath(argv[argv.index('--exe') + 1])
    if '-j' in argv:
        jobs = int(argv[argv.index('-j') + 1])
    cmds = ctest_commands()
    by_length = sorted(cmds, key=lambda s: cmds[s].get('frames', 0))
    scns = by_length
    if '--scenarios' in argv:
        want = argv[argv.index('--scenarios') + 1].split(',')
        scns = [s for s in by_length if s in want]
    if '--affected' in argv:
        hit = set(affected(argv[argv.index('--affected') + 1]))
        scns = [s for s in scns if s in hit]
        print(f'affected scenarios: {", ".join(scns) or "none"}', flush=True)
    if '--corrupt' in argv:
        i = argv.index('--corrupt')
        rel, names = argv[i + 1], []
        for a in argv[i + 2:]:
            if a.startswith('-'):
                break
            names.append(a)
        src = open(os.path.join(ROOT, 'tools', 'corruptions.py'), encoding='utf-8').read()
        ns = {}
        exec(compile(src.split('def main')[0], 'corrupt.py', 'exec'), ns)
        path = os.path.join(ROOT, rel)
        orig = open(path, encoding='utf-8', newline='').read()
        missed = 0
        try:
            for entry in ns['CORR'][rel]:
                name, old, new = entry[:3]
                if names and name not in names:
                    continue
                # a probe of the corrupted code (optional 4th item): only the scenarios where it ran can catch it
                run = scns
                if len(entry) > 3:
                    hit = set(affected(entry[3]))
                    run = [x for x in scns if x in hit]
                    if not run:
                        print(f'{name}: no scenario runs it ({entry[3]})', flush=True)
                        missed += 1
                        continue
                if orig.count(old) != 1:
                    print(f'{name}: the corruption does not apply ({orig.count(old)} matches)', flush=True)
                    missed += 1
                    continue
                open(path, 'w', encoding='utf-8', newline='').write(orig.replace(old, new))
                ok, log = build()
                if not ok:
                    print(f'{name}: BUILD FAILED\n{log}', flush=True)
                    missed += 1
                    continue
                t0 = time.time()
                res = check(run, cmds, jobs, stop_at_first=True)
                bad = [r for r in res if not r[1]]
                if bad:
                    print(f'{name}: caught by {bad[0][0]}: {bad[0][2]} ({time.time() - t0:.0f} s)', flush=True)
                else:
                    print(f'{name}: 0 of {len(res)} failed - NOT CAUGHT ({time.time() - t0:.0f} s)', flush=True)
                    missed += 1
        finally:
            open(path, 'w', encoding='utf-8', newline='').write(orig)
            build()
        return 1 if missed else 0
    t0 = time.time()
    res = check(scns, cmds, jobs)
    bad = [r for r in res if not r[1]]
    print(f'{len(res) - len(bad)} of {len(res)} scenarios the same ({time.time() - t0:.0f} s)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

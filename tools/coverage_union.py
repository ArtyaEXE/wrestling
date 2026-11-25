"""Branch coverage of the native code over all test sessions (wwf_engine --report files).

    python coverage_union.py [--unreachable FILE] REPORT...

Prints every branch with its total and the sessions that reached it. Branches and native entries nobody reaches are
listed as NOT COVERED / NEVER RUN, except those named in the unreachable file (with the reason why the shipped game
never takes them; a name ending in `*` stands for every name it starts). Always exits 0: it reports, the comparison
tests decide.
"""
import os
import re
import sys
from collections import defaultdict


def load_unreachable(path):
    known = {}
    for line in open(path, encoding="utf-8"):
        line = line.split("#", 1)[0].strip() if line.lstrip().startswith("#") else line.strip()
        if "|" in line:
            name, reason = line.split("|", 1)
            known[name.strip()] = reason.strip()
    return known


def lookup(known, name):
    if name in known:
        return known[name]
    for k, reason in known.items():
        if k.endswith("*") and name.startswith(k[:-1]):
            return reason
    return None


def main():
    args = sys.argv[1:]
    known = {}
    if len(args) >= 2 and args[0] == "--unreachable":
        known = load_unreachable(args[1])
        args = args[2:]
    totals = defaultdict(int)
    where = defaultdict(list)
    native_runs = defaultdict(int)
    for path in args:
        if not os.path.exists(path):
            print(f"missing report: {path}")
            continue
        session = os.path.basename(path).replace(".report", "")
        for line in open(path):
            n = re.match(r"native (.+?)\s+ran\s+(\d+),", line)
            if n:
                native_runs[n.group(1).strip()] += int(n.group(2))
            m = re.match(r"\s+branch (.+?)\s+(\d+)(?:\s+<- not covered)?\s*$", line)
            if m:
                name, hits = m.group(1), int(m.group(2))
                totals[name] += hits
                if hits:
                    where[name].append(session)

    never = sorted(n for n, k in native_runs.items() if k == 0 and lookup(known, n) is None)
    never_known = sorted(n for n, k in native_runs.items() if k == 0 and lookup(known, n) is not None)
    print(f"native entries run by the sessions: {len(native_runs) - len(never) - len(never_known)} of {len(native_runs)}"
          f" ({len(never_known)} unreachable in the shipped game)")
    for n in never:
        print(f"  native {n:38s} <- NEVER RUN (not compared with the original)")

    gaps = [n for n in totals if not totals[n] and lookup(known, n) is None]
    unreachable = [n for n in totals if not totals[n] and lookup(known, n) is not None]
    print(f"branches covered by all sessions: {len(totals) - len(gaps) - len(unreachable)} of {len(totals)}"
          f" ({len(unreachable)} unreachable in the shipped game, {len(gaps)} gaps)")
    for n in sorted(totals):
        if totals[n]:
            status = ", ".join(where[n])
        elif lookup(known, n) is not None:
            status = f"unreachable: {lookup(known, n)}"
        else:
            status = "<- NOT COVERED"
        print(f"  {n:45s} {totals[n]:8d}  {status}")
    for n in sorted(k for k in set(known) - set(totals) - set(native_runs) if not k.endswith("*")):
        print(f"  (unreachable list names {n!r}, which no report has: stale entry?)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

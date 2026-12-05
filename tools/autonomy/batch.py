"""Find related calls and check moved modules against their legacy dependencies."""
import argparse
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
import re
import shutil
from time import perf_counter

from build_env import ROOT, environment, run
from sources import link_inputs, semantic_parser


@dataclass(frozen=True, order=True)
class Site:
    path: str
    line: int
    column: int
    owner: str
    caller: str
    kind: str
    name: str
    callee: str

    @property
    def location(self):
        return f'{self.path}:{self.line}:{self.column}'


CALLS = {'call', 'resolved-indirect-call'}


def linked_sources(build, env, scope):
    rows, _, missing, *_ = link_inputs(build, env)
    if missing:
        raise ValueError(f'no compile command for {", ".join(missing)}')
    selected = [row for row in rows if not scope or Path(row['file']).relative_to(ROOT).as_posix() in scope]
    absent = scope - {Path(row['file']).relative_to(ROOT).as_posix() for row in selected}
    if absent:
        raise ValueError(f'no wwf_game object for {", ".join(sorted(absent))}')
    if not selected:
        raise ValueError('no wwf_game objects to inspect')
    return selected


def read_sites(build, env, rows, scope):
    parse = semantic_parser(build, env, 'autonomy-batch-ast.exe')
    sites = set()
    with ThreadPoolExecutor(max_workers=6) as pool:
        for row, result, _ in pool.map(parse, rows):
            if result.returncode:
                raise ValueError(f'{row["file"]}: {result.stderr.strip()}')
            for text in result.stdout.splitlines():
                path, line, column, owner, caller, kind, name, callee = text.split('\t')
                if path.startswith('engine/src/') and (not scope or path in scope):
                    sites.add(Site(path, int(line), int(column), owner, caller, kind, name, callee))
    return sorted(sites)


def related_calls(sites, targets, depth):
    incoming = defaultdict(list)
    frontier = set()
    for site in sites:
        if site.kind in CALLS and site.callee:
            incoming[site.callee].append(site)
            if site.name in targets:
                frontier.add(site.callee)
    visited = set()
    for distance in range(1, depth + 1):
        if not frontier:
            break
        group = sorted(site for callee in frontier for site in incoming[callee])
        yield distance, group
        visited.update(frontier)
        frontier = {site.caller for site in group if site.caller} - visited


def symbol_failures(build, env, rows, names):
    tool = shutil.which('llvm-nm', path=env['PATH'])
    if not tool:
        raise ValueError('llvm-nm is required to check the object references')
    pattern = re.compile(r'(?<![\w])(?:' + '|'.join(map(re.escape, sorted(names))) + r')(?=\(|\s*$)')
    for row in rows:
        obj = build/row['output']
        symbols = run([tool, '--undefined-only', '--demangle', obj], env=env, capture_output=True, text=True)
        for line in symbols.stdout.splitlines():
            if pattern.search(line):
                yield f'{row["output"]}: {line.strip()}'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--source', action='append', default=[], help='linked source path relative to arcade')
    parser.add_argument('--call', action='append', default=[], help='callee name to discover and group')
    parser.add_argument('--depth', type=int, default=1, help='levels of callers to show')
    parser.add_argument('--forbid-call', action='append', default=[], help='reject a call in source or an object reference')
    parser.add_argument('--forbid-stack-registers', action='store_true', help='reject A12 and SP accesses in scoped sources')
    args = parser.parse_args()
    if args.depth < 1 or not (args.call or args.forbid_call or args.forbid_stack_registers):
        parser.error('select a query or check and use a positive depth')
    if (args.forbid_call or args.forbid_stack_registers) and not args.source:
        parser.error('boundary checks require explicit --source paths')

    start = perf_counter()
    env = environment()
    build = args.build.resolve()
    scope = {Path(path).as_posix() for path in args.source}
    rows = linked_sources(build, env, scope)
    sites = read_sites(build, env, rows, scope)
    indexed = perf_counter()
    for distance, group in related_calls(sites, set(args.call), args.depth):
        print(f'Callers at distance {distance} ({len(group)}):')
        for site in group:
            print(f'  {site.location} {site.owner} -> {site.name} [{site.kind}]')
    failures = []
    for site in sites:
        forbidden_call = site.kind in CALLS and site.name in args.forbid_call
        stack = site.kind == 'stack-register' or (site.kind == 'register-index' and site.name == '12')
        if forbidden_call or (args.forbid_stack_registers and stack):
            failures.append(f'{site.location} {site.owner}: {site.name} [{site.kind}]')
    if args.forbid_call:
        failures.extend(symbol_failures(build, env, rows, set(args.forbid_call)))
    for failure in failures:
        print('Legacy dependency: ' + failure)
    print(f'{len(rows)} linked units, {len(failures)} boundary violations. '
          f'Index {indexed - start:.2f}s, query and object checks {perf_counter() - indexed:.2f}s.')
    return bool(failures)


if __name__ == '__main__':
    raise SystemExit(main())

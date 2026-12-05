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
                if kind != 'function-definition' and path.startswith('engine/src/') and (not scope or path in scope):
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


def plan_rewrites(sites, rules):
    edits = defaultdict(dict)
    for path, owner, old, new, expected in rules:
        path = Path(path).as_posix()
        if not old.isidentifier() or not new.isidentifier() or int(expected) < 1:
            raise ValueError('a rewrite needs two identifiers and a positive expected count')
        matches = [site for site in sites if site.path == path and site.kind == 'call' and site.name == old
                   and (owner == '*' or site.owner == owner)]
        if len(matches) != int(expected) or len({site.callee for site in matches}) != 1:
            raise ValueError(f'{path}: expected {expected} calls to one {old} overload, found {len(matches)}')
        for site in matches:
            location = (site.line, site.column)
            if location in edits[path]:
                raise ValueError(f'{site.location}: overlapping rewrite rules')
            edits[path][location] = (old, new)
    return edits


def rewrite_sources(edits, apply):
    rewritten = {}
    for path, changes in sorted(edits.items()):
        source = ROOT/path
        lines = source.read_bytes().splitlines(keepends=True)
        for (line, column), (old, new) in sorted(changes.items(), reverse=True):
            original = lines[line - 1]
            start = column - 1
            end = start + len(old.encode())
            if original[start:end] != old.encode() or not original[end:].lstrip().startswith(b'('):
                raise ValueError(f'{path}:{line}:{column}: expected a direct callee token')
            lines[line - 1] = original[:start] + new.encode() + original[end:]
            print(f'{path}:{line}:{column} {old} -> {new}')
        rewritten[source] = b''.join(lines)
    # Validate the entire batch before writing any file.
    if apply:
        for source, content in rewritten.items():
            source.write_bytes(content)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--source', action='append', default=[], help='linked source path relative to arcade')
    parser.add_argument('--call', action='append', default=[], help='callee name to discover and group')
    parser.add_argument('--depth', type=int, default=1, help='levels of callers to show')
    parser.add_argument('--forbid-call', action='append', default=[], help='reject a call in source or an object reference')
    parser.add_argument('--forbid-stack-registers', action='store_true', help='reject A12 and SP accesses in scoped sources')
    parser.add_argument('--rewrite', action='append', nargs=5, default=[],
                        metavar=('SOURCE', 'OWNER', 'OLD', 'NEW', 'COUNT'),
                        help='preview direct callee replacements, using * for any caller in the source')
    parser.add_argument('--apply', action='store_true', help='write the validated replacements')
    args = parser.parse_args()
    if args.depth < 1 or not (args.call or args.forbid_call or args.forbid_stack_registers or args.rewrite):
        parser.error('select a query or check and use a positive depth')
    if (args.forbid_call or args.forbid_stack_registers) and not args.source:
        parser.error('boundary checks require explicit --source paths')
    if args.apply and (not args.rewrite or args.forbid_call or args.forbid_stack_registers):
        parser.error('apply a rewrite before rebuilding and checking the boundary')

    start = perf_counter()
    env = environment()
    build = args.build.resolve()
    scope = {Path(path).as_posix() for path in [*args.source, *(rule[0] for rule in args.rewrite)]}
    rows = linked_sources(build, env, scope)
    sites = read_sites(build, env, rows, scope)
    indexed = perf_counter()
    for distance, group in related_calls(sites, set(args.call), args.depth):
        print(f'Callers at distance {distance} ({len(group)}):')
        for site in group:
            print(f'  {site.location} {site.owner} -> {site.name} [{site.kind}]')
    if args.rewrite:
        try:
            rewrite_sources(plan_rewrites(sites, args.rewrite), args.apply)
        except ValueError as error:
            parser.error(str(error))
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

"""Cut set for the virtual machine: what holds each machine symbol and how much work removes it.

Run it on the call graph an audit saved (tools/autonomy/audit.py --call-graph):

    python tools/autonomy/cutset.py build/wwf-ai-calls.json.gz

For every gsp_* symbol the graph sees it lists the functions that call it. When the direct caller is
a shared wrapper (a header function such as `call` or `call_cpp`), one more level is expanded: those
are the sites a conversion actually touches. The report also splits the holder files into gameplay,
attract/screens and cabinet, because the milestone only needs the game path.

The memory accessors are the exception the table makes visible: rd_word/wr_word (and the inlined
gsp_rd/gsp_wr behind them) are called from every game file, so their group is closed by replacing the
accessor implementation once, not by editing 117 files.
"""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import player_linkage  # the gameplay/attract/service label shared with the linkage report

WRAPPER = ('/game/game.h:', '/game/process_frame.h:', '/machine/cpu/gsp.h:')


def location_of(key, nodes):
    return nodes.get(key, {}).get('location', '')


def wrapper_location(location):
    return any(part in location.replace('\\', '/') for part in WRAPPER)


def load(path):
    if path.suffix == '.gz':
        import gzip
        with gzip.open(path, 'rt', encoding='utf8') as f:
            return json.load(f)
    return json.loads(path.read_text(encoding='utf8'))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('graph', type=Path, help='compressed call graph from audit.py --call-graph')
    parser.add_argument('--out', type=Path, help='write the table here (TSV)')
    parser.add_argument('--depth', type=int, default=1, help='wrapper levels to expand (default 1)')
    parser.add_argument('--linked', type=Path,
                        help='machine-dependencies.tsv: mark the symbols the link gate checks (they need a link change, '
                             'the other rows are header helpers that vanish with their callers)')
    args = parser.parse_args()
    graph = load(args.graph)
    linked = set()
    if args.linked:
        for line in args.linked.read_text(encoding='utf8').splitlines()[1:]:
            if line.strip():
                linked.add(line.split('\t')[0])
    nodes, edges = graph['nodes'], graph['edges']
    print(f'graph revision: {graph.get("revision", "?")[:8]}')
    callers = defaultdict(set)
    for caller, callee, _kind, _site in edges:
        callers[callee].add(caller)
    by_name = defaultdict(list)
    for key, node in nodes.items():
        by_name[node['name']].append(key)

    def sites(keys, depth):
        """Functions that call these nodes, expanding shared wrappers `depth` times."""
        found, frontier = set(), set(keys)
        for _ in range(depth + 1):
            callers_now = {caller for callee in frontier for caller in callers.get(callee, ())}
            found |= {caller for caller in callers_now if not wrapper_location(location_of(caller, nodes))}
            frontier = {caller for caller in callers_now if wrapper_location(location_of(caller, nodes))}
            if not frontier:
                break
        return found

    symbols = sorted({node['name'] for node in nodes.values() if node['name'].startswith('gsp_')})
    rows = []
    for symbol in symbols:
        keys = by_name[symbol]
        direct = sites(keys, 0)
        effective = sites(keys, args.depth)
        files = sorted({location_of(caller, nodes).split(':')[0].split('/')[-1] for caller in effective})
        counts = Counter(player_linkage.bucket(name) for name in files)
        rows.append([symbol, len(direct), len(effective), len(files), counts['gameplay'], counts['attract'],
                     counts['service'], ' '.join(sorted({nodes.get(caller, {}).get('name', '?') for caller in effective})[:12]), ' '.join(files)])
    rows.sort(key=lambda row: -row[2])
    if args.out:
        import csv
        with args.out.open('w', encoding='utf8', newline='') as f:
            writer = csv.writer(f, delimiter='\t', lineterminator='\n')
            writer.writerow(['symbol', 'linked', 'direct_callers', 'sites', 'files', 'gameplay', 'attract', 'service',
                             'callers', 'files_list'])
            writer.writerows([row[:1] + [int(row[0] in linked)] + row[1:] for row in rows])
        print(f'cut set: {args.out}')
    print(f'{"symbol":<26} {"direct":>7} {"sites":>6} {"files":>6}  gameplay/attract/service')
    if linked:
        print('-- gate symbols: the link must stop naming them --')
        for symbol, direct, effective, files, gameplay, attract, service, _, _ in rows:
            if symbol in linked:
                print(f'{symbol:<26} {direct:>7} {effective:>6} {files:>6}  {gameplay}/{attract}/{service}')
        print('-- header helpers: they go away with the code that calls them --')
        for symbol, direct, effective, files, gameplay, attract, service, _, _ in rows:
            if symbol not in linked:
                print(f'{symbol:<26} {direct:>7} {effective:>6} {files:>6}  {gameplay}/{attract}/{service}')
    else:
        for symbol, direct, effective, files, gameplay, attract, service, _, _ in rows:
            print(f'{symbol:<26} {direct:>7} {effective:>6} {files:>6}  {gameplay}/{attract}/{service}')


if __name__ == '__main__':
    main()

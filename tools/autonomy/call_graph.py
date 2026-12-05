"""Explore the linked player's source calls and separately reviewed continuations."""
import argparse
from collections import defaultdict
import gzip
import json
from pathlib import Path
import re
import subprocess
import tempfile

from build_env import ROOT
from evidence import digest
from remaining import MACHINE_SITES


DEFERRED = {'sleep', 'sleep_task', 'transfer_process', 'create_process', 'spawn_process'}
OPEN_CALLS = {'indirect-call', 'return-indirect-call', 'registry-indirect-call',
              'unresolved-registration', 'unresolved-callback-return', 'template-call-pattern'}
EVIDENCE = {
    'call': 'прямой вызов', 'indirect': 'возможный обработчик', 'register': 'регистрация',
    'dispatch': 'возможный переход', 'candidate': 'возможная цель', 'wake': 'после ожидания',
    'move-wake': 'после ожидания по регистрации', 'wake-set': 'обработчик зависит от приёма',
    'resume': 'продолжение', 'write': 'записывает', 'read': 'читает',
}


def bind_move_wakes(report, open_sites, node, link):
    """Match wake registrations by sequence, object or code, and step."""
    records = {'MoveSequence': 'ThreeEdgeInput', 'CircleSequence': 'CircleInput'}

    def instance(family, usr, storage):
        if family == 'PowerupCodes':
            return storage
        scope = usr.rpartition('@F@')[0]
        return scope if f'@S@{records[family]}>' in scope else ''

    bindings = defaultdict(set)
    requests = defaultdict(set)
    for kind, owner, location, family, index, storage, target in report.get('move_wake_facts', ()):
        if kind == 'move-wake-binding':
            scope = instance(family, owner, storage)
            if scope and storage:
                bindings[family, scope, index].add((storage, target, location))
        elif kind == 'move-wake-request':
            requests[owner, location].add((family, index, storage))
    _, calls = report['call_graph_sources']
    instances = {family: {instance(family, target, '') for _, _, target, name, _ in calls if name == 'bind'} - {''}
                 for family in records}
    instances['PowerupCodes'] = {scope for family, scope, _ in bindings if family == 'PowerupCodes'}
    complete_index = all(unit['ast_ok'] for unit in report['units'])
    matched = []
    for (owner, location), slots in sorted(requests.items()):
        open_site = (owner, location, 'deferred-target')
        if open_site not in open_sites or len(slots) != 1:
            continue
        (family, index, storage), = slots
        concrete = instance(family, owner, storage)
        scopes = {concrete} if concrete else instances[family]
        if not scopes or bool(concrete) != bool(storage) or (not concrete and not complete_index):
            continue
        candidates = [bindings[family, scope, index] for scope in sorted(scopes)]
        if any(len(rows) != 1 or not next(iter(rows))[1] for rows in candidates):
            continue
        targets = sorted({(target, loc) for rows in candidates for bound, target, loc in rows
                          if not concrete or storage == bound})
        if not targets:
            continue
        if concrete:
            link(owner, targets[0][0], 'move-wake', location)
            open_sites.remove(open_site)
        else:
            # Each shared method refers to its receiver. The caller may choose
            # which move object to use, so these registrations are candidates.
            hub = f'targets:move-wake:{family}:{index}'
            node(hub, f'{family}::wakes[{index}]')
            link(owner, hub, 'wake-set', location)
            for target, registration in targets:
                link(hub, target, 'candidate', registration)
        matched.append(dict(owner=owner, location=location, family=family, index=index, storage=storage, targets=targets,
                            status='matched-registration' if concrete else 'candidates'))
    return matched


def call_graph(report):
    nodes, edges, open_sites = {}, set(), set()
    review_errors = []

    def node(key, name, location=''):
        if key:
            entry = nodes.setdefault(key, dict(name=name))
            if location and 'location' not in entry:
                entry['location'] = location

    def link(caller, target, kind, location):
        if caller and target:
            edges.add((caller, target, kind, location))

    definitions, calls = report['call_graph_sources']
    for key, name, location in definitions:
        node(key, name, location)
    for caller, owner, target, name, location in calls:
        node(caller, owner, location)
        node(target, name)
        link(caller, target, 'call', location)
        if name in DEFERRED and not target.startswith('c:@F@'):
            open_sites.add((caller, location, 'deferred-target'))

    groups = {'registry_dispatch_targets': report.get('registry_dispatch_targets', [])}
    groups.update({f'return:{key}': value for key, value in report.get('return_dispatch_targets', {}).items()})
    groups.update({f'storage:{key}': value for key, value in report.get('storage_dispatch_targets', {}).items()})
    names = {'registered-callback': 'register', 'resolved-indirect-call': 'indirect'}
    machine_sites = defaultdict(set)
    for site in report['sites']:
        caller, family, location = site['usr'], site['family'], site['location']
        if not caller:
            continue
        node(caller, site['owner'], location)
        if family in MACHINE_SITES:
            machine_sites[caller].add((location, family, site['operand'], site['status']))
        if (family in OPEN_CALLS and site['status'] == 'unknown') or (
                family == 'template-call-pattern' and not site['indexed_calls']):
            open_sites.add((caller, location, family))
        if site['status'] == 'excluded':
            continue
        target = site.get('callee_usr')
        if family in names and target:
            node(target, site['operand'])
            link(caller, target, names[family], location)
        group = None
        if site.get('target_set') == 'registry_dispatch_targets':
            group = 'registry_dispatch_targets'
        elif family == 'return-indirect-call' and 'target_set' in site:
            group = f'return:{site["target_set"]}'
        elif 'storage_flow' in site:
            group = f'storage:{site["storage_flow"]}'
        if group and groups.get(group):
            # Keep a target set as a hub. A dispatch site does not call every member.
            hub = f'targets:{group}'
            node(hub, 'Возможные цели ' + group)
            link(caller, hub, 'dispatch', location)
            for target in groups[group]:
                node(target, target)
                link(hub, target, 'candidate', '')

    move_wakes = bind_move_wakes(report, open_sites, node, link)
    routes = {}
    try:
        routes['score'] = score_route(nodes, link, node)
    except (ValueError, OSError) as changed:
        review_errors.append(str(changed))
    if 'score' in routes:
        proven_wake = routes['score']['wake']
        open_sites = {site for site in open_sites if site[1:] != (proven_wake, 'deferred-target')}
    for key, sites in machine_sites.items():
        nodes[key]['machine_sites'] = sorted(sites)
    return dict(schema=1, revision=report['revision'], player_sha256=report['binaries']['wwf_game'],
                reference_sha256=report['binaries'].get('wwf_engine'),
                source_scope=report['scope'], linked_units=len(report['units']), nodes=nodes, edges=sorted(edges),
                open_sites=sorted(open_sites), review_errors=review_errors, routes=routes, move_wakes=move_wakes,
                gaps=report['gaps'], runtime_evidence=report['runtime_evidence'])


def score_route(nodes, link, node, root=ROOT):
    """Show how the first attract stage returns on this revision."""
    attract = 'engine/src/game/attract_screens.cpp'
    score = 'engine/src/game/score_attract.cpp'
    button = 'engine/src/machine/player_button_wait.cpp'

    def locate(path, fragment):
        lines = (root/path).read_text(encoding='utf-8').splitlines()
        hits = [(index, line.index(fragment) + 1) for index, line in enumerate(lines, 1) if fragment in line]
        if len(hits) != 1:
            raise ValueError(f'Перепроверить путь рекордов. Изменилось место {path} с фрагментом {fragment!r}')
        line, column = hits[0]
        return f'{path}:{line}:{column}'

    def find(path, name, pattern=''):
        matches = [key for key, entry in nodes.items()
                   if entry['name'] == name and entry.get('location', '').startswith(path + ':') and pattern in key]
        if len(matches) != 1:
            raise ValueError(f'Перепроверить путь рекордов. Неоднозначный обработчик {path} {name}')
        return matches[0]

    names = {entry['name'] for entry in nodes.values()}
    typed = 'resume_attract_after_scores' in names
    typed_wait = 'finish_wait_destination' in names
    if typed:
        enter = locate(attract, 'return start_score_attract(c);')
        writer = locate(attract, 'begin_nested_screen(c, NestedScreenExit::score_attract)')
        read = locate(score, 'end_nested_screen(c, {NestedScreenExit::score_attract})')
        destination = locate(attract, 'return loop_next<0>(c);')
        if typed_wait:
            locate(score, 'if (!gsp_nmodules) {')
        else:
            locate(score, 'if (gsp_nmodules) c->pc = restore_process_word(c);')
        write_return = find(attract, 'loop_step')
        slot = 'state:score-attract-continuation'
        node(slot, 'Завершение рекордов в состоянии задачи C++', writer)
        saved = 'В состоянии задачи C++ сохраняется этап выхода из рекордов.'
        consumed = 'Последняя страница завершает этап рекордов и передаёт управление заставке напрямую.'
        summary = 'Игровая сборка определяет следующий экран по состоянию задачи C++. Старое слово восстанавливается для совместимых снимков.'
    else:
        enter = locate(attract, 'if (i == 0) return start_score_attract(c);')
        writer = locate(attract, 'push_process_return(c, at(back));')
        locate(attract, 'jsrp(c, a.screens[i], kBack[i]);')
        destination = locate(attract, '{kBack[0], loop_next<0>}')
        read = locate(score, 'c->pc = rd_long(c, c->r[A12]);')
        write_return = find(attract, 'jsrp')
        slot = 'state:score-attract-return'
        node(slot, 'Адрес следующей сцены после рекордов', writer)
        saved = 'При запуске сохраняется адрес следующей сцены.'
        consumed = 'Последняя страница читает сохранённый адрес из старого стека.'
        summary = 'Вход и выход из рекордов связаны сохранённым адресом в старом стеке.'
    logo_start = locate(attract, 'if (i == 1 && try_start_dcs_logo')
    locate(score, 'gsp_native_register_entry(show.entry, begin, "show_hstd")')
    if typed_wait:
        page_wait = locate(score, 'return start_attract_button_wait(c, score_wait_exit(')
        locate(score, 'if (i + 1 < show.pages.size()) return open_page')
        finish = locate(button, 'return finish_score_button_wait(c, exit);')
        save_wait = locate(button, 'if (!begin_button_wait(c, exit))')
        read_wait = locate(button, 'if (const auto exit = end_button_wait(c))')
        wait_entry = find(button, 'start_attract_button_wait', 'ButtonWaitExit')
        score_exit = find(score, 'finish_score_button_wait')
        wait_slot = 'state:button-wait-continuation'
        wait_label = 'Страница рекордов в состоянии ожидания C++'
        summary = 'Текущая страница рекордов и выход к логотипу задаются состоянием задачи C++. Формат совместимых снимков сохранён.'
    else:
        page_wait = locate(score, 'return start_attract_button_wait(c, page(table).after_input')
        locate(score, 'if (i + 1 < show.pages.size()) open_page')
        finish = locate(button, 'resume_score_button_wait(c, parent)')
        save_wait = locate(button, 'push_process_return(c, parent);')
        read_wait = locate(button, 'const auto parent = rd_long(c, c->r[A12]);')
        wait_entry = find(button, 'start_attract_button_wait')
        score_exit = find(score, 'resume_score_button_wait')
        wait_slot = 'state:button-wait-return'
        wait_label = 'Адрес обработчика после ожидания кнопки'
    wake = locate(button, 'sleep_task(c, wait.sleeper, 1, wait.wake, locals);')
    locate(button, 'gsp_native_register_entry(wait.wake, check_button,')

    delay = find(button, 'delay')
    check_button = find(button, 'check_button')
    wait_finish = find(button, 'finish')
    link(write_return, slot, 'write', writer)
    link(slot, score_exit, 'read', read)
    link(delay, check_button, 'wake', wake)
    if not typed:
        link(score_exit, find(attract, 'loop_next', '<#Vi0>'), 'resume', destination)
    node(wait_slot, wait_label, save_wait)
    link(wait_entry, wait_slot, 'write', save_wait)
    link(wait_slot, wait_finish, 'read', read_wait)
    probes = ['score display: return to attract', 'DCS logo: prepare rotating groups']
    if typed:
        probes.append('score display: typed attract return')
    if typed_wait:
        probes.append('wait_on_butn: typed return')
    steps = [
        ('Цикл заставки запускает таблицу рекордов.', enter),
        (saved, writer),
        ('Таблица ждёт кнопку или тайм-аут.', page_wait),
        ('Планировщик будит обработчик кнопки.', wake),
        ('Обработчик передаёт управление таблице.', finish),
        (consumed, read),
        ('Следующий шаг заставки запускает логотип DCS.', destination),
    ]
    if 'finish_attract_return' in names:
        logo = 'engine/src/machine/player_dcs_logo.cpp'
        logo_exit = locate(logo, 'return finish_attract_return(c, scene.after, {AttractExit::dcs});')
        locate(attract, 'const auto exit = static_cast<AttractExit>(i - 1);')
        logo_slot = 'state:attract-screen-continuation'
        node(logo_slot, 'Следующий экран в задаче заставки C++', logo_start)
        link(find(attract, 'loop_step'), logo_slot, 'write', logo_start)
        link(logo_slot, find(logo, 'end_logo'), 'read', logo_exit)
        steps.append(('После логотипа DCS цикл переходит к спортивному логотипу.', logo_exit))
        probes.extend(['attract screen: typed return', 'show_sports_logo'])
    return dict(name='Заставка → рекорды → логотип DCS', wake=wake, probes=probes, summary=summary, steps=steps)


def source_link(location):
    path, line, column = location.rsplit(':', 2)
    target = f'{(ROOT/path).as_posix()}:{line}'
    return f'[{Path(path).name}:{line}:{column}](<{target}>)'


def tree(graph, roots, reverse, depth, limit, all_links=False):
    adjacent = defaultdict(set)
    nodes = graph['nodes']
    for caller, target, kind, location in graph['edges']:
        if not all_links and kind in ('candidate', 'dispatch', 'register'):
            continue
        if reverse:
            caller, target = target, caller
        adjacent[caller].add((target, kind, location))
    seen = {}

    def label(key):
        entry = nodes[key]
        arg = re.search(r'<#Vi(\d+)>', key)
        return entry['name'] + (f'<{arg[1]}>' if arg else '')

    def render(key, level, kind='', location=''):
        source = location or nodes[key].get('location', '')
        at = f' · {source_link(source)}' if source else ''
        relation = f'[{EVIDENCE[kind]}] ' if kind else ''
        repeated = seen.get(key, depth + 1) <= level
        yield f'{"  " * level}- {relation}{label(key)}{at}{" (уже показан)" if repeated else ""}'
        if not repeated:
            seen[key] = level
        if repeated or level >= depth:
            return
        related = sorted(adjacent[key], key=lambda item: (item[1] == 'call', label(item[0]), item))
        for target, kind, location in related[:limit]:
            yield from render(target, level + 1, kind, location)
        if len(related) > limit:
            yield f'{"  " * (level + 1)}- Ещё связей в графе: {len(related) - limit}'

    for key in roots:
        yield from render(key, 0)


def verify_score(graph, route, build):
    build = build.resolve()
    player, reference = (build/f'{name}.exe' for name in ('wwf_game', 'wwf_engine'))
    if digest(player) != graph['player_sha256'] or digest(reference) != graph.get('reference_sha256'):
        raise ValueError('Сборка изменилась. Пересоздайте карту перед проверкой.')
    frames = 4500
    base = ['--headless', str(frames), '--trace-game', '--cmos', '']
    with tempfile.TemporaryDirectory(prefix='score-graph-', dir=build) as cwd:
        trace = str(Path(cwd)/'score.trace')
        for binary, flags in ((reference, ['--no-natives', '--trace', trace]),
                              (player, ['--compare-trace', trace])):
            result = subprocess.run([binary, *base, *flags], cwd=cwd, capture_output=True,
                                    text=True, errors='replace')
            if result.returncode != 0:
                raise ValueError(f'{binary.name}: {result.stderr.strip()}')
    probes = dict(re.findall(r'^\s*branch (.+?) +([0-9]+)$', result.stdout, re.M))
    hits = {key: int(probes.get(key, 0)) for key in route['probes']}
    counters = dict(re.findall(r'^CPU (frame dispatches|synchronous dispatches|synchronous calls|traps) (\d+)$',
                               result.stdout, re.M))
    if not all(hits.values()) or len(counters) != 4 or any(int(count) for count in counters.values()):
        raise ValueError('Прогон не подтвердил выход из рекордов и запуск логотипа с нулевыми счётчиками CPU.')
    return frames


def example(graph, route, verified_frames=0):
    yield f'# {route["name"]}'
    yield ''
    yield 'Шаги, сверенные по исходникам. Каждая ссылка ведёт к месту перехода или передачи состояния.'
    yield ''
    for index, (step, location) in enumerate(route['steps'], 1):
        yield f'{index}. {step} {source_link(location)}'
    yield ''
    yield route.get('summary', 'Вход и выход из рекордов связаны сохранённым адресом в старом стеке.')
    if verified_frames:
        yield ''
        yield (f'**Проверено в игре.** Совпали все {verified_frames:,} кадров с эталоном. '
               'Игра вышла из рекордов и запустила логотип DCS. Все четыре счётчика CPU равны нулю.').replace(',', ' ')
    yield f'\nРевизия {graph["revision"][:8]} · единиц сборки {graph["linked_units"]}.'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('graph', type=Path, help='compressed JSON generated by audit.py --call-graph')
    select = parser.add_mutually_exclusive_group()
    select.add_argument('--function', help='function name or exact Clang USR')
    select.add_argument('--site', help='project-relative file:line of a machine access or scheduled wake')
    select.add_argument('--example', choices=['score'])
    parser.add_argument('--verify-score', type=Path, help='compare the score route in the matching build directory')
    parser.add_argument('--depth', type=int, default=2)
    parser.add_argument('--branches', type=int, default=8)
    parser.add_argument('--all-links', action='store_true', help='also show registered and candidate targets')
    parser.add_argument('--out', type=Path, help='write UTF-8 Markdown')
    args = parser.parse_args()
    if args.depth < 0 or args.branches < 1:
        parser.error('depth must be nonnegative and branches must be positive')
    if args.verify_score and args.example != 'score':
        parser.error('--verify-score requires --example score')
    with gzip.open(args.graph, 'rt', encoding='utf8') as stream:
        graph = json.load(stream)
    if args.example:
        if args.example not in graph['routes']:
            parser.error('the score route needs review after source changes')
        route = graph['routes'][args.example]
        try:
            frames = verify_score(graph, route, args.verify_score) if args.verify_score else 0
        except (OSError, ValueError) as error:
            parser.error(str(error))
        lines = list(example(graph, route, frames))
    elif args.function or args.site:
        wake_owners = {entry['owner'] for entry in graph.get('move_wakes', ())
                       if entry['location'].rsplit(':', 1)[0] == args.site}
        wake_owners.update(caller for caller, location, family in graph['open_sites']
                           if family == 'deferred-target' and location.rsplit(':', 1)[0] == args.site)
        roots = sorted(key for key, entry in graph['nodes'].items()
                       if key in wake_owners or (args.function and args.function in (key, entry['name'])) or
                       (args.site and any(site[0].rsplit(':', 1)[0] == args.site
                                          for site in entry.get('machine_sites', ()))))
        if not roots:
            parser.error('no matching function or legacy site')
        upstream = tree(graph, roots, True, args.depth, args.branches, args.all_links)
        downstream = tree(graph, roots, False, args.depth, args.branches, args.all_links)
        lines = ['# Кто вызывает', '', *upstream, '', '# Что следует дальше', '', *downstream]
        sites = sorted({(location, family, operand) for key in roots
                        for location, family, operand, status in graph['nodes'][key].get('machine_sites', ())
                        if status != 'excluded' and (not args.site or location.rsplit(':', 1)[0] == args.site)})
        if sites:
            lines.extend(['', '# Обращения к старой машине', ''])
            lines.extend(f'- {source_link(location)} · {family} · {operand}' for location, family, operand in sites)
        gaps = [(location, family) for caller, location, family in graph['open_sites'] if caller in roots]
        if gaps:
            lines.extend(['', '# Неуточнённые связи', ''])
            lines.extend(f'- {source_link(location)} · {family}' for location, family in gaps)
    else:
        kinds = defaultdict(int)
        for _, _, kind, _ in graph['edges']:
            kinds[kind] += 1
        lines = [f'Сборка {graph["revision"][:8]} · {graph["linked_units"]} единиц трансляции',
                 f'Узлов: {len(graph["nodes"])} · связей: {len(graph["edges"])}.',
                 f'Прямых вызовов: {kinds["call"]} · проверенных связей ожидания и возврата: {kinds["wake"]+kinds["resume"]}.',
                 f'Мест с неуточнённой связью: {len(graph["open_sites"])}.']
        wakes = defaultdict(lambda: defaultdict(int))
        for wake in graph.get('move_wakes', ()):
            wakes[wake.get('family', 'MoveSequence')][wake['status']] += 1
        for family, counts in sorted(wakes.items()):
            lines.append(f'{family}: {counts["matched-registration"]} сопоставлений по регистрации, '
                         f'{counts["candidates"]} общих мест с кандидатами.')
        lines.extend(graph['review_errors'])
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    else:
        print(*lines, sep='\n')


if __name__ == '__main__':
    main()

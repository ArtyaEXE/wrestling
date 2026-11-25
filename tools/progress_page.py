"""A page with the progress of the long runs (tests, corruption checks, the native frames' recon): build/progress.html,
rewritten every few seconds; it reloads itself in the browser. It only reads logs.

    python tools/progress_page.py [SECONDS]

Reads: build/engine/Testing/Temporary/LastTest.log(.tmp) (ctest, as it goes), build/tmp_ai/qs1/plan.txt (what the
current batch is: "corrupt NAME" / "step TEXT" lines), build/tmp_ai/qs1/*.log (corruption results "NAME: X of Y
failed", test summaries), build/tmp_ai/recon6_run.log (the recon), and the running processes (tasklist).
"""
import csv
import glob
import html
import io
import os
import re
import subprocess
import sys
import time

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
B = os.path.join(ROOT, 'build')
QS = os.path.join(B, 'tmp_ai', 'qs1')
OUT = os.path.join(B, 'progress.html')


def read(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def processes():
    try:
        out = subprocess.run(['tasklist', '/FO', 'CSV', '/NH'], capture_output=True, text=True, errors='replace',
                             timeout=10).stdout
    except Exception:
        return {}
    counts = {}
    for row in csv.reader(io.StringIO(out)):
        if row:
            name = row[0].lower()
            for k in ('wwf_engine.exe', 'ctest.exe', 'ninja.exe', 'cl.exe', 'link.exe', 'audio_codes.exe',
                      'blitter_random.exe', 'dcsrip.exe'):
                if name == k:
                    counts[k] = counts.get(k, 0) + 1
    return counts


def ctest_progress():
    d = os.path.join(B, 'engine', 'Testing', 'Temporary')
    tmp, done = os.path.join(d, 'LastTest.log.tmp'), os.path.join(d, 'LastTest.log')
    live = os.path.exists(tmp) and (not os.path.exists(done) or os.path.getmtime(tmp) >= os.path.getmtime(done))
    text = read(tmp if live else done)
    started = re.findall(r'^\d+/\d+ Testing: (\S+)', text, re.M)
    passed = len(re.findall(r'^Test Passed\.', text, re.M))
    failed_names = []
    for m in re.finditer(r'^\d+/\d+ Testing: (\S+)(.*?)(?=^\d+/\d+ Testing: |\Z)', text, re.M | re.S):
        if re.search(r'^Test Failed', m.group(2), re.M):
            failed_names.append(m.group(1))
    total = 0
    for p in sorted(glob.glob(os.path.join(QS, 'test*.log')), key=os.path.getmtime)[-5:]:
        m = re.findall(r'out of (\d+)', read(p))
        if m:
            total = int(m[-1])
    finished = passed + len(failed_names)
    running = [n for n in started if n not in failed_names][finished - len(failed_names):] if live else []
    mtime = os.path.getmtime(tmp if live else done) if os.path.exists(tmp if live else done) else 0
    return dict(live=live, passed=passed, failed=failed_names, finished=finished, total=total, started=len(started),
                mtime=mtime, running=running[-8:])


def corruption_results():
    res = {}
    for p in glob.glob(os.path.join(QS, '*.log')):
        for m in re.finditer(r'^(.+?): (\d+) of (\d+) failed', read(p), re.M):
            res[m.group(1)] = (int(m.group(2)), int(m.group(3)), os.path.getmtime(p))
    return res


def plan():
    items = []
    for line in read(os.path.join(QS, 'plan.txt')).splitlines():
        line = line.strip()
        if line.startswith('corrupt '):
            items.append(('corrupt', line[8:].strip()))
        elif line.startswith('step '):
            items.append(('step', line[5:].strip()))
    return items


def recon():
    text = read(os.path.join(B, 'tmp_ai', 'recon6_run.log'))
    m = re.search(r'^(\d+) scenarios', text, re.M)
    total = int(m.group(1)) if m else 0
    done = len(re.findall(r'^\S+ -?\d+(?: |$)', text, re.M))  # "SCENARIO RC ..." lines (not the "N scenarios" one)
    return total, max(done, 0), 'done' in text.splitlines()[-1:] if text else False


def bar(done, total):
    pct = 0 if not total else min(100, round(100 * done / total))
    return f'<div class="bar"><div style="width:{pct}%"></div><span>{done} / {total or "?"} ({pct}%)</span></div>'


def page():
    now = time.strftime('%H:%M:%S')
    ct = ctest_progress()
    cr = corruption_results()
    pl = plan()
    rt, rd, rfin = recon()
    h = [f'''<!doctype html><html lang="ru"><head><meta charset="utf-8"><meta http-equiv="refresh" content="5">
<title>WWF: прогресс</title><style>
body{{font:15px system-ui,sans-serif;margin:24px;background:#15171c;color:#e6e6e6}}
h1{{font-size:20px}} h2{{font-size:16px;margin-top:26px;color:#9cc4ff}}
.bar{{position:relative;height:22px;background:#2a2e37;border-radius:4px;width:520px}}
.bar div{{height:100%;background:#3d8b5a;border-radius:4px}} .bar span{{position:absolute;left:8px;top:2px}}
table{{border-collapse:collapse}} td,th{{padding:3px 12px 3px 0;text-align:left}} th{{color:#aaa;font-weight:normal}}
.ok{{color:#6fd18f}} .bad{{color:#ff7a7a}} .wait{{color:#aaa}} .run{{color:#ffd166}} small{{color:#888}}
</style></head><body><h1>WWF engine — прогресс <small>обновлено {now}, страница обновляется сама</small></h1>''']

    live = ct['mtime'] and time.time() - ct['mtime'] < 180  # ctest writes its log as tests finish
    corr = [n for k, n in pl if k == 'corrupt']
    current = next((n for n in corr if n not in cr), None) if pl else None
    if live and current:
        act = f'идёт проверка порчи «{html.escape(current)}»: в код специально внесена ошибка, тесты должны её поймать'
    elif live:
        act = 'идёт прогон тестов'
    else:
        act = 'тесты сейчас не идут (журнал давно не обновлялся)'
    h.append(f'<h2>Сейчас</h2><p class="run">{act}</p>')

    h.append('<h2>Тесты (текущий или последний прогон)</h2>')
    state = 'идёт' if live else 'последний прогон'
    when = time.strftime('%H:%M:%S', time.localtime(ct['mtime'])) if ct['mtime'] else '?'
    h.append(f'<p>{state}, запись в журнал в {when}</p>' + bar(ct['finished'], ct['total']))
    h.append(f'<p class="ok">прошли: {ct["passed"]}</p>')
    if ct['failed'] and live and current:
        h.append(f'<p class="ok">упали (порча поймана, так и должно быть): {len(ct["failed"])}</p>')
    elif ct['failed']:
        h.append('<p class="bad">упали: ' + ', '.join(html.escape(n) for n in ct['failed']) + '</p>')
    else:
        h.append('<p class="wait">упавших нет</p>')

    if pl:
        caught = sum(1 for n in corr if n in cr and cr[n][0] > 0)
        missed = [n for n in corr if n in cr and cr[n][0] == 0]
        done = sum(1 for n in corr if n in cr)
        h.append('<h2>Текущая проверка</h2>' + bar(done, len(corr)))
        h.append(f'<p>порчи: проверено {done} из {len(corr)}, поймано {caught}'
                 + (f', <span class="bad">не поймано: {", ".join(map(html.escape, missed))}</span>' if missed else '')
                 + '</p><table><tr><th>шаг</th><th>результат</th></tr>')
        first_open = True
        for kind, name in pl:
            if kind == 'corrupt':
                if name in cr:
                    f, t, _ = cr[name]
                    cls = 'ok' if f else 'bad'
                    txt = f'поймана: упало {f} из {t}' if f else f'НЕ поймана (0 из {t})'
                elif first_open:
                    cls, txt, first_open = 'run', 'идёт…', False
                else:
                    cls, txt = 'wait', 'впереди'
                h.append(f'<tr><td>порча «{html.escape(name)}»</td><td class="{cls}">{txt}</td></tr>')
            else:
                h.append(f'<tr><td>{html.escape(name)}</td><td class="wait">после порч</td></tr>')
        h.append('</table>')

    h.append('<h2>Замер нативных кадров</h2>')
    if rt:
        h.append(bar(rd, rt) + (f'<p class="ok">готово</p>' if rfin else ''))
    else:
        h.append('<p class="wait">не запущен</p>')
    h.append('</body></html>')
    return '\n'.join(h)


def main():
    period = float(sys.argv[1]) if len(sys.argv) > 1 else 5
    while True:
        text = page()
        tmp = OUT + '.tmp'
        with open(tmp, 'w', encoding='utf-8') as f:
            f.write(text)
        os.replace(tmp, OUT)
        time.sleep(period)


if __name__ == '__main__':
    main()

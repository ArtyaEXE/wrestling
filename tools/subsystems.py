"""Groups the modules the game links (WRESTLE.CMD: build/linked.txt) into subsystems and sums their code lines (build/modules.txt)."""
import sys
lines = {}
for l in open('modules.txt', encoding='latin-1'):
    n, f, _ = l.split('|', 2)
    lines[f[:-4].upper()] = int(n)
linked = [l.strip() for l in open('linked.txt') if l.strip()]
cat = {
    'Ядро: планировщик процессов, утилиты': ['MPROC', 'MAIN', 'UTIL', 'STRING', 'TABLES', 'PATCH', 'SQUARE'],
    'Рендер/дисплей/палитры (железо)': ['DISPLAY', 'PAL', 'SCREEN', 'BAKGND', 'CROWD'],
    'Анимационная VM': ['ANIM'],
    'Бой: общая логика, столкновения, канаты, реакции, ИИ': ['WRESTLE', 'WRESTLE2', 'SPECIAL', 'COLLIS', 'ROPES', 'GETUP', 'DRONE'] + [f'REACT{i}' for i in range(1, 10)],
    'Бойцы: код персонажей': ['BAM', 'BRET', 'DOINK', 'LEX', 'RAZOR', 'SHAWN', 'TAKER', 'YOKO'],
    'ДАННЫЕ: анимационные скрипты SEQ': [m for m in linked if 'SEQ' in m],
    'HUD/прогресс/награды/выбор бойца': ['LIFEBAR', 'PROGRESS', 'AWARD', 'SELECT', 'STORIES', 'FIREWORK'],
    'Атракт/меню/сервис/аудит/рекорды': ['ATTRACT', 'MENU', 'ADJUST', 'AUDIT', 'DIAG', 'TEST', 'HSTD'],
    'Звук (команды DCS)': ['DCSSOUND'],
}
seen, tot = set(), 0
for k, ms in cat.items():
    ms = [m for m in ms if m in linked]
    s = sum(lines.get(m, 0) for m in ms)
    seen |= set(ms); tot += s
    print(f"{s:6d}  {k}: {' '.join(ms)}")
rest = [m for m in linked if m not in seen]
r = sum(lines.get(m, 0) for m in rest); tot += r
print(f"{r:6d}  прочее: {' '.join(rest)}")
print(f"{tot:6d}  ИТОГО строк (без комментариев и пустых)")

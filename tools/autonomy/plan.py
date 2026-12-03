"""Render the short work plan from the same records shipped in the JSON ledger."""
from collections import Counter, defaultdict


def render(r):
    moves=r['moves']
    active=[m for m in moves if m['steps']]
    refs={s for m in active for s in m['reference_scenarios']}
    groups=defaultdict(list)
    for m in active:
        if m['rule']: groups[m['rule']].append(m)
    categories=Counter(t[1] for m in active for t in m['steps'])
    counts=Counter(s['family'] for s in r['sites'])
    indirect=r['cpp_indirect_summary']
    unmapped=indirect['template_patterns']-indirect['template_patterns_with_indexed_calls']
    confirmed=[s for s in r['sites'] if s['status']=='confirmed']
    scenes={scene for s in confirmed for scene in s.get('scenarios',[])}
    families={'register-index':'Доступ к регистру по индексу','register-file':'Обращение к полю регистров',
              'stack-register':'Обращение к SP','cpu-state':'Состояние CPU и флаги',
              'other-gsp-member':'Прочие поля машины, роль требует проверки','unclassified-array':'Массивы с неустановленной ролью',
              'compatibility-call-or-jump':'Вызов или переход через слой совместимости',
              'indirect-call':'Косвенная цель C++','dispatch-or-fallback':'Низкоуровневый диспетчер или ловушка',
              'stack-convention':'Машинное соглашение о стеке','callback-registry':'Реестр обработчиков',
              'process-continuation':'Продолжение задачи'}
    lines=['# Остаток до автономной сборки wwf_game','',f"Срез исходников игры `{r['revision'][:10]}`. "
           f"Объектов на входе линкера: {len(r['units'])}. Проверена карта PE. "
           f"Разобраны Clang: {sum(u['ast_ok'] for u in r['units'])} из {len(r['units'])}.",
           '', '## Подтверждено', '',
           f"В EXE обнаружены {len(r['binary_cpu'])} символов CPU. В сгенерированной таблице {len(moves)} программы. "
           f"Из них у {len(active)} есть шаги интерпретатора. Из {sum(categories.values())} записей "
           f"{sum(m['processor_steps'] for m in active)} относятся к процессороподобным операциям. "
           f"Игровых команд {categories['game-command']}, структурных возвратов {categories['return-marker']}. "
           f"Строки и операнды сверены с байтами PE. На {len(r['history_57'])} исторических адресах проверен переход от шагов к прямому действию.",
           '',f"На {len(r['scenarios'])} парных маршрутах покадрово проверено {sum(s['frames'] for s in r['scenarios'].values())} кадров. "
           f"Для {len(confirmed)} конкретных мест есть свидетельство исполнения в игровом C++ на {len(scenes)} разных маршрутах. "
           "Код после условного перехода автоматически не получает этот статус.",'']
    for w in r['witnesses']:
        examples=', '.join(f'{s} × {v}' for s,v in w['hits'][:3])
        lines.append(f"- {' → '.join(w['path'])}. `{w['location']}`. Маршрутов с вызовом {len(w['hits'])}. {examples}.")
    if 'slide_cursor' in r:
        slide = r['slide_cursor']
        lines.append(f"- Команда 96 прошла через курсор на {len(slide['hits'])} маршрутах "
                     f"({sum(n for _,n in slide['hits'])} вызовов). Проверенный граф обработчика до границы "
                     "чтения и записи игровой памяти свободен от обращений к виртуальным регистрам и стеку.")
    lines+=['','## Семейства работ','',
            '| Семейство | Мест в исходниках / адресов | Сценарии с доказательством для места |',
            '|---|---:|---|']
    for family,n in counts.most_common():
        fam_scenes={scene for s in confirmed if s['family']==family for scene in s.get('scenarios',[])}
        coverage=str(len(fam_scenes)) if fam_scenes else 'нет привязки к месту'
        lines.append(f"| {families.get(family,family)} | {n} | {coverage} |")
    lines+=['',f"У {len(groups)} разных форм программ есть процессороподобные шаги. "
            f"Эталон посетил начальный адрес {sum(bool(m['reference_scenarios']) for m in active)} программ интерпретатора на {len(refs)} маршрутах. "
            f"Игровой счётчик зарегистрированного входа сработал у {sum(bool(m['player_entries']) for m in active)} таких адресов. "
            "Внутренний прямой вызов может пройти мимо этого счётчика.",
            '', 'Формы — кандидаты на общее правило переноса; конкретные поля, флаги и цели нужно проверить по строкам ведомости. Наиболее повторяемые формы. В колонке покрытия указаны маршруты с посещением адреса в эталоне.',
            '', '| Правило (операции) | Адреса | Маршруты |','|---|---:|---:|']
    for k,ms in sorted(groups.items(),key=lambda kv:(-len(kv[1]),kv[0]))[:5]:
        pattern=' '.join(s[0] for s in ms[0]['steps'])
        lines.append(f"| `{pattern}` | {len(ms)} | {len({s for m in ms for s in m['reference_scenarios']})} |")
    lines+=['','## Что пока не поддаётся оценке','',
            f"В исходнике оригинала учтено {len(r['original_indirect'])} косвенных переходов. У {len(r['unresolved_table_slots'])} "
            f"из {r['original_table_slots']} ячеек исходных таблиц требуется разбор вызывающей стороны. "
            f"Выделены {len(r['fallbacks'])} запасные ветки с известным условием. В C++ обнаружено "
            f"{indirect['unknown_call_sites']} мест вызова с неизвестной целью и {counts['unclassified-array']} массивов с неустановленной ролью. "
            f"У {unmapped} выражений в шаблонах отсутствует привязка к экземплярам. "
            "Соответствие между этими множествами частичное. Алиасы, ушедшие через параметры и память, виртуальные методы, "
            "выбор функций из таблиц и восстановление задач из сохранений могут добавлять пути. "
            "Список единиц с ошибками разбора, внешние библиотеки и границы анализа перечислены в gaps. "
            "Числа мест пересекаются: обращение к SP также может войти в учёт всего файла регистров. "
            "Верхняя граница числа инженерных задач и сроков пока не установлена.",'',
            '## Три приоритета','',
            '1. Разрешить цели резервных и косвенных вызовов из игрового цикла, таблиц анимации и возобновления задач. Для каждого оставить путь, доказанное исключение или явную неопределённость.',
            '2. Начать отвязку виртуальных регистров и стека с подтверждённой команды движения. Передать явный контекст бойца, курсор анимации и параметры, затем проверить те же парные маршруты.',
            '3. Переносить повторяющиеся формы программ по ведомости move_rules. Для каждого семейства сверять операнды, цели переходов, регистры и флаги. В конце удалить слой CPU из линковки игрока и повторить игровую приёмку.','']
    return '\n'.join(lines)

# Меню и настройки: каноны и сравнение с нами (2026-12-01)

Основа для проектирования всех меню игры. «У нас» — ветка `experiments` (`front_menu.cpp`), на `master` своих меню пока нет.

## На кого равняемся

| Образец | Что это | Чем полезен |
|---|---|---|
| **Arcade Archives / Arcade Archives 2** (Hamster) | официальные переиздания аркад | канон меню настроек для одной аркадной игры |
| **Capcom Fighting Collection 2** | сборник аркадных файтингов | тренировка, онлайн, фильтры экрана |
| **Mortal Kombat: Legacy Kollection** (Digital Eclipse) | сборник файтингов эпохи Midway | ближайший родственник: тоже Midway 90-х, оцифрованные бойцы |
| **Zelda 64: Recompiled** | перекомпилированный порт, как наш гибрид | меню порта поверх оригинальной игры |
| Руководства по UX меню и по доступности | Game Accessibility Guidelines и обзоры | правила навигации, применения и сброса |

## Сравнение

✅ — есть, 🟡 — частично, ❌ — нет, ⛔ — не нужно по решению владельца.

### Экран и изображение

| Канон | У нас |
|---|---|
| Фильтры и масштаб: чёткий, целочисленный, сглаженный (ACA, CFC2 — восемь фильтров) | ✅ SHARP, PIXEL, SMOOTH |
| Эффект ЭЛТ: строки развёртки (все) | ✅ SCANLINES |
| Эффект ЭЛТ расширенный: изгиб кинескопа, затемнение углов, шум (ACA2, MK Legacy) | ❌ |
| Пропорции 4:3 или квадратные пиксели | ✅ ASPECT |
| Размер и положение картинки на экране (ACA) | ❌ |
| Рамка или обои по бокам вместо чёрных полей (ACA, CFC2) | ❌ |
| Полный экран | ✅ |
| Широкий экран (Zelda Recomp) | ❌, отдельная большая задача |

### Звук

| Канон | У нас |
|---|---|
| Общая громкость, музыка, эффекты отдельно (все) | ✅ |
| Отдельно голос диктора, если он отделим (руководства по доступности) | ❌ |
| Звук в атракте вкл./выкл. (ACA) | ❌ |

### Управление

| Канон | У нас |
|---|---|
| Переназначение клавиш | ✅ клавиатура, оба игрока |
| **Геймпад: поддержка и переназначение** (все) | ❌ **нет совсем**, только клавиатура |
| Несколько сохранённых раскладок (ACA2 — пять) | ❌ |
| Автоогонь или турбо на кнопки (ACA) | ❌, для файтинга не нужно |
| Подсказки на экране показывают текущие кнопки | 🟡 проверить |
| Меню работает с мышью, клавиатурой и геймпадом (Zelda Recomp) | 🟡 мышь и клавиатура есть, геймпада нет |

### Игра

| Канон | У нас |
|---|---|
| Сложность и скорость (ACA: настройки DIP автомата) | ✅ DIFFICULTY, MATCH SPEED |
| Прочие настройки автомата: время раунда, число раундов и т. п. | ❌, проверить, что из CMOS осмысленно |
| **Секретные коды как переключатели в меню** (MK Legacy: коды стали опциями) | ❌. У нас есть коды усилений (`--powerups`: мгновенные комбо, ринг-ауты, гипер), сейчас только из командной строки |
| Выбор арены, таймер (MK Legacy) | ❌, у WWF одна арена |
| Сброс к заводским, по разделу и целиком | 🟡 только для управления |

### Сохранения

| Канон | У нас |
|---|---|
| Быстрое сохранение и загрузка | 🟡 F7/F8, без меню и без слотов |
| Несколько слотов (ACA2: четыре плюс быстрый) | ❌ |
| Перемотка назад на несколько секунд (ACA2) | ❌. Возможна: игра детерминирована, есть снимки состояния |
| Сохранение при выходе, продолжение при запуске (ACA) | ❌ |

### Режимы

| Канон | У нас |
|---|---|
| Обычная игра, как на автомате | ✅ Play |
| Тренировка | 🟡 есть, но спрятана третьим вариантом в вопросе о поясе |
| Онлайн | 🟡 приватный кооператив; против друг друга по сети — нет |
| Рекордный режим или испытание с таблицей (ACA: Hi Score / Time Attack) | ❌ |
| Быстрый перезапуск матча (MK Legacy) | ❌ |
| Выход из игры в меню | ❌ |

### Тренировка (канон файтингов)

| Канон | У нас |
|---|---|
| Бесконечная жизнь и шкала | ✅ |
| Остановленное время | ✅ |
| Манекен: стоит, блокирует, прыгает; запись и повтор действий | 🟡 только стоит |
| Отображение ввода | ❌ |
| Урон удара и комбо, счётчик комбо | 🟡 счётчик комбо у игры свой |
| **Список приёмов бойца** (все; MK Legacy — на экране во время игры) | ❌. Данные есть: `engine/scenarios/combos.txt` |
| Сброс позиции, снимки ситуаций | ❌ |
| Хитбоксы, кадровые данные | ❌, для WWF это редкость, низкий приоритет |

### Дополнительно

| Канон | У нас |
|---|---|
| Музей: история, арты, биографии бойцов (Digital Eclipse) | ❌, по желанию |
| Справка по управлению, карточка автомата (CFC2) | ❌ |

### Правила устройства меню (руководства по UX)

| Правило | У нас |
|---|---|
| «Назад» всегда возвращает на шаг выше, Esc закрывает по одному уровню | 🟡 проверить на всех экранах |
| Одинаковая навигация во всех меню | 🟡 у страницы управления своя навигация |
| Изменения применяются сразу; рискованные — с подтверждением и откатом | ✅ сразу; рискованных пока нет |
| Сброс к умолчаниям: по разделу и целиком | 🟡 только управление |
| Подтверждение разрушительных действий | ✅ сброс управления |
| Настройки отдельно от сохранений, переживают обновления | ✅ свои файлы: `.audio`, `.controls`, `display.txt` |
| Значения по умолчанию — для большинства, а не для разработчика | 🟡 обсудить: развёртка по умолчанию? |
| Подсказка к выбранному пункту | 🟡 только на странице управления |
| Масштаб интерфейса, крупный текст | ❌, низкий приоритет |

## Главные пробелы по важности

1. **Геймпад.** Его ожидает каждый игрок файтинга. Нужны поддержка, переназначение и навигация по меню.
2. **Выход из игры** в главном меню.
3. **Тренировка — отдельным пунктом** главного меню, со своей страницей настроек манекена.
4. **Список приёмов бойца:** в паузе и в тренировке.
5. **Коды усилений как переключатели** (мгновенные комбо, ринг-ауты, гипер и т. д.), по образцу MK Legacy.
6. **Сохранения:** слоты и, возможно, перемотка назад.
7. **Единые правила для всех меню:** «назад», сброс по разделу, подсказки.
8. **Режим против друг друга по сети** — если нужен.
9. **Фон по бокам, расширенный ЭЛТ, музей** — по желанию.

## Источники

- [Arcade Archives (Wikipedia)](https://en.wikipedia.org/wiki/Arcade_Archives), [Arcade Archives (Namco wiki)](https://namco.fandom.com/wiki/Arcade_Archives), [ACA2 NEOGEO: 15 новых функций](https://www.arcadearchives.com/en/aca2neogeo-introduction/), [ACA RACK'EM UP](https://www.arcadearchives.com/en/title/aca-414/), [shmups.system11.org об ACA2](https://shmups.system11.org/viewtopic.php?t=67085&start=5610), [Steam: Retro Classix](https://steamcommunity.com/app/1540470/discussions/0/3106892784334108556)
- [Capcom Fighting Collection 2 (Wikipedia)](https://en.wikipedia.org/wiki/Capcom_Fighting_Collection_2), [Capcom: Extra Features](https://www.capcom-games.com/cfc2/en-us/feature/), [NoobFeed](https://www.noobfeed.com/reviews/capcom-fighting-collection-2-review), [Steam Deck HQ](https://steamdeckhq.com/game-reviews/capcom-fighting-collection-2/), [Game Rant](https://gamerant.com/capcom-fighting-collection-2-review/)
- [Digital Eclipse: MK Legacy Kollection FAQ](https://www.digitaleclipse.com/media/mortal-kombat-legacy-kollection-launch-faq), [VGC review](https://www.videogameschronicle.com/review/mortal-kombat-legacy-kollection/), [Wikipedia](https://en.wikipedia.org/wiki/Mortal_Kombat:_Legacy_Kollection)
- [Zelda64Recomp README](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/dev/README.md), [DeepWiki: General and Gameplay Settings](https://deepwiki.com/Zelda64Recomp/Zelda64Recomp/9.4-general-and-gameplay-settings), [DeepWiki: Audio Settings](https://deepwiki.com/Zelda64Recomp/Zelda64Recomp/9.3-audio-settings)
- Тренировка: [cohost: обзор тренировок старых файтингов](https://cohost.org/Small-Nerd/post/1891455-a-review-of-some-old), [toptier.gg: список функций](https://toptier.gg/the-definitive-list-of-features-that-every-fighting-game-should-have), [Game Rant: лучшие тренировки](https://gamerant.com/best-training-modes-fighting-games/)
- UX меню: [bugnet.io: хорошее меню настроек](https://bugnet.io/blog/how-to-design-a-good-options-menu), [abratabia: меню и навигация](https://www.abratabia.com/game-ui-design/game-menus.php), [gamesbyhyper: Main Menu (CommonUI)](https://gamesbyhyper.com/docs/ui/main-menu/), [strayspark: меню настроек UE5](https://www.strayspark.studio/blog/commonui-mvvm-settings-menu-ue5-2026)
- Доступность: [Game accessibility (Wikipedia)](https://en.wikipedia.org/wiki/Game_accessibility), [Game UI Accessibility Checklist](https://uipeeps.com/resources/game-ui-accessibility-checklist), [nastyrodent: цвет, субтитры, переназначение](https://nastyrodent.com/accessibility-in-game-design/)

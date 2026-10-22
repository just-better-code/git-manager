# Хендоф — 2026-10-22

Користувач відновив ціль після релізу Alpha 1. Загальна ціль активна й не завершена: користувач ще має особисто перевірити та схвалити реалізацію.

Початкова **Alpha 1** (`0.2.0-alpha.1`, Ubuntu `0.2.0~alpha.1`) зафіксована в `e242cae0`. Після відновлення реалізовано дзеркальні зовнішні scrollbars/номери diff та ширину назви файла. Оновлення пакується як Ubuntu revision 1: `0.2.0~alpha.1-1`. Записи `.15` збережені як історія перевірок коду.

## Зафіксований стан

- Гілка: `feature/smartgit-workspace`. Index Editor і metadata refresh зафіксовані в `63621f81` — `feat: add independent index editing and refresh external Git changes`. Поточне наступне оновлення — зовнішні scrollbars і ширина назви diff.
- Попередні завершені етапи: єдине дерево branches/remotes/tags із наскрізним фільтром (`ca0dcc19`); компактний diff без штучних порожніх рядків і захищений відкат окремого блока working tree (`7d8adbfd`).
- Index Editor уже реалізований, а не відкладений: вибрати файл → **Repository → Index Editor…**. HEAD read-only, Index і Working Tree редагуються та зберігаються незалежно; є перенесення блоків/рядків, Undo, захист від зовнішніх змін. Вхід також через контекстне меню файла або конфігуровану команду toolbar.
- Виправлено застарілі `M` після зовнішнього коміту: окремий watcher Git metadata, підтримка linked worktrees, збереження clean Working Tree row без автоматичного вибору історичного коміту.
- Згадка про повну генерацію Codex міститься в README; AI-generated коментарі прибрані з коду. AI-позначок у повідомлення комітів не додавати.
- Поточна реалізація й обмеження описані в [SMARTGIT-PARITY.md](SMARTGIT-PARITY.md), технічні деталі — у [DEVELOPMENT.md](DEVELOPMENT.md).

## Пакет для користувача

Останній готовий пакет: [**Git Manager Alpha 1, revision 1** — `git-manager_0.2.0~alpha.1-1_amd64.deb`](../build/packages/git-manager_0.2.0~alpha.1-1_amd64.deb), Ubuntu 26.04 amd64. Містить desktop launcher та git-flow-next 2.1.0. Після встановлення повністю перезапустити застосунок.

SHA-256: `0b5cd756ae18411f67e5b8774c95b33a3af596edad81900c0aafde504dc43820`.

Артефакти `build/` і локальні журнали не зберігаються в Git. `.16` не створювався: після `.15` користувач замовив Alpha 1.

## Перевірки Alpha 1 revision 1

- Верифікація `/tmp/git-manager-alpha1-revision1-verification.log`: packaged binary працював 4 секунди, launcher/runtime/licenses/Flow пройшли перевірку, apt simulation успішно оновила встановлену `0.2.0~alpha.1` до `0.2.0~alpha.1-1`.
- Збірка й пакування: `/tmp/git-manager-alpha1-revision1-package.log`. Відтворення: `bash scripts/dev.sh package '0.2.0~alpha.1-1'`.
- Цільові перевірки diff і Workspace та зображення наведені в розділі «Виконано після відновлення» нижче.

## Перевірки початкової Alpha 1

- Реальна збірка application/indexer/relauncher успішна. `--version` у розпакованому пакеті: `Git Manager 0.2.0-alpha.1`; заголовок вікна позначає Alpha 1.
- Верифікатор перевірив launcher/icons/licenses/runtime/engine, справжній packaged binary працював 4 секунди; apt simulation встановлення успішна. Журнали: `/tmp/git-manager-alpha1-package.log`, `/tmp/git-manager-alpha1-verification.log`.
- Через `dpkg --compare-versions` підтверджено: `.15 < 0.2.0~alpha.1 < 0.2.0`. Під час симуляції Alpha 1 попередній пакет уже не був установлений, тому вона перевіряла встановлення, а не фактичне оновлення.
- `bash -n scripts/package-ubuntu.sh` та `git diff --check` пройшли. Функціональні тести не повторювалися: змінилися лише версія, пакування й документація; перевірки коду `.15` наведені нижче.

## Фактично виконані перевірки етапу .15

- IndexEditorState: 10 pass, без failures; точні staged/working bytes, незалежні saves, Git clean filters, CRLF/EOF, mode/flags, новіший staging інших файлів, stale/lock, odd paths, split index, linked worktree, unborn HEAD. Журнал: `/tmp/git-manager-index-editor-backend-final.log`.
- Цільовий Workspace-прогін: 7 pass; UI saves/cancel/error та автоматичне оновлення після зовнішніх комітів/refs. Журнал: `/tmp/git-manager-index-editor-ui-final.log`. Після останньої правки підписів повторені UI-перевірки: 4 pass, `/tmp/git-manager-index-editor-delivery-tests.log`.
- RepoViewAutoRefresh пройшов перевірку відсутності циклу refresh: `/tmp/git-manager-index-editor-refresh-final.log`.
- Скриншот Index Editor переглянутий: `build/verification/index-editor.png`.
- Пакет .15 перевірено: launcher/icons/licenses/runtime/engine, справжній packaged binary працював 4 секунди, apt simulation оновлення .14 → .15 успішна. Журнал: `/tmp/git-manager-preview15-verification.log`.
- Повний набір тестів на .15 повторно не запускався. Для цього завершення з документацією нових тестів не потрібно.

## Виконано після відновлення

1. Назва файла в toolbar отримує потрібну ширину до 480 px замість попередніх 180 px. Якщо місця недостатньо, скорочується посередині; повний шлях залишається в tooltip. `src/ui/DoubleTreeWidget.cpp`.
2. Дзеркальні тонкі scrollbars та номери рядків за `.reference/Screenshot_20261022_170949.png`: `scroll → numbers → old code | new code → numbers → scroll`. Видимі зовнішні вертикальні QScrollBar 8 px синхронізовані з native scroll model; код і горизонтальна прокрутка лишаються LTR. `src/ui/DiffEditor.*`, `src/ui/SideBySideDiff.cpp`.
3. Вирівнювання меж панелей користувач **скасував**. Не змінювати їх за скриншотом 170245: там місце для номерів рядків.

Цільові перевірки: SideBySideDiff — 7 pass, Workspace — 4 pass. Перевірені зовнішня вертикальна навігація, горизонтальний offset довгого рядка, точні source bytes, вставка/видалення, folds/search, кнопки відкату, Main/History, staged/unstaged/historical content і два репозиторії. Журнали: `/tmp/git-manager-outer-diff-tests.log`, `/tmp/git-manager-outer-workspace-tests.log`. Переглянуті зображення в `build/verification/outer-diff/`. Повний набір не повторювався.

У пакуванні Alpha 1 реалізовано збірку target `gittyup` замість default build: він залежить від `gittyup-indexer` та `gittyup-relauncher`, тому всі executable актуальні без зайвого збирання тестів. `git-manager` є лише OUTPUT_NAME. Версія `.deb` тепер походить із генерованого `DebianVersion.txt`, без автоматичного preview-суфікса.

Подальший функціональний залишок: групування/пошук репозиторіїв, усі stash у дереві, staging блоків із центру side-by-side, overview, синхронізація прокрутки three-way Index Editor, видалення index entry, розширені операції з історією. Повний перелік — у parity-документі; не звужувати загальну ціль до цих двох UI-штрихів.

## Постійні обмеження

- Спілкування українською. Не пушити без нової вказівки; upstream не додавати як push remote.
- Git-записи перевіряти на тимчасових репозиторіях. Цей checkout дозволений як read-only fixture для профілювання навігації.
- Discover виключений. Наповнення локалізації поза ціллю; розширюваний реєстр en/uk зберегти.
- Уникати Python без потреби. Тести — цільові для зміненої поведінки, Git-записів і ризику втрати даних.
- Перед роботою читати AGENTS.md та skill `git-manager-dev`. Зелений тест або готовий пакет не замінюють схвалення користувача.

# Хендоф — 2026-10-22

Роботу зупинено за прямою вказівкою користувача після фіналізації поточного етапу. Не продовжувати автоматично. Загальна ціль не завершена: користувач ще має особисто перевірити та схвалити реалізацію.

## Зафіксований стан

- Гілка: `feature/smartgit-workspace`. Останній коміт коду: `63621f81` — `feat: add independent index editing and refresh external Git changes`.
- Попередні завершені етапи: єдине дерево branches/remotes/tags із наскрізним фільтром (`ca0dcc19`); компактний diff без штучних порожніх рядків і захищений відкат окремого блока working tree (`7d8adbfd`).
- Index Editor уже реалізований, а не відкладений: вибрати файл → **Repository → Index Editor…**. HEAD read-only, Index і Working Tree редагуються та зберігаються незалежно; є перенесення блоків/рядків, Undo, захист від зовнішніх змін. Вхід також через контекстне меню файла або конфігуровану команду toolbar.
- Виправлено застарілі `M` після зовнішнього коміту: окремий watcher Git metadata, підтримка linked worktrees, збереження clean Working Tree row без автоматичного вибору історичного коміту.
- Згадка про повну генерацію Codex міститься в README; AI-generated коментарі прибрані з коду. AI-позначок у повідомлення комітів не додавати.
- Поточна реалізація й обмеження описані в [SMARTGIT-PARITY.md](SMARTGIT-PARITY.md), технічні деталі — у [DEVELOPMENT.md](DEVELOPMENT.md).

## Пакет для користувача

Останній готовий пакет: [`git-manager_0.1.0~preview20261022.15_amd64.deb`](../build/packages/git-manager_0.1.0~preview20261022.15_amd64.deb), Ubuntu 26.04 amd64. Містить desktop launcher та git-flow-next 2.1.0. Після встановлення повністю перезапустити застосунок.

SHA-256: `f022db36df6049a1c3291956487846c870f8c93bec17c22bb65e16dbae006659`.

Артефакти `build/` і локальні журнали не зберігаються в Git. `.16` не створювався. Коміт хендофу змінює лише документацію, тому новий пакет не потрібний.

## Фактично виконані перевірки етапу .15

- IndexEditorState: 10 pass, без failures; точні staged/working bytes, незалежні saves, Git clean filters, CRLF/EOF, mode/flags, новіший staging інших файлів, stale/lock, odd paths, split index, linked worktree, unborn HEAD. Журнал: `/tmp/git-manager-index-editor-backend-final.log`.
- Цільовий Workspace-прогін: 7 pass; UI saves/cancel/error та автоматичне оновлення після зовнішніх комітів/refs. Журнал: `/tmp/git-manager-index-editor-ui-final.log`. Після останньої правки підписів повторені UI-перевірки: 4 pass, `/tmp/git-manager-index-editor-delivery-tests.log`.
- RepoViewAutoRefresh пройшов перевірку відсутності циклу refresh: `/tmp/git-manager-index-editor-refresh-final.log`.
- Скриншот Index Editor переглянутий: `build/verification/index-editor.png`.
- Пакет .15 перевірено: launcher/icons/licenses/runtime/engine, справжній packaged binary працював 4 секунди, apt simulation оновлення .14 → .15 успішна. Журнал: `/tmp/git-manager-preview15-verification.log`.
- Повний набір тестів на .15 повторно не запускався. Для цього завершення з документацією нових тестів не потрібно.

## Наступна робота — лише після відновлення користувачем

1. Дати назві файла більше ширини в рядку керування diff: `.reference/Screenshot_20261022_170245.png`. Зараз `DiffTitle` у `src/ui/DoubleTreeWidget.cpp` обмежений 180 px. Зберегти компактний спільний рядок і доступність команд на вузькому вікні.
2. Дзеркальні тонкі scrollbars та номери рядків за `.reference/Screenshot_20261022_170949.png`: `scroll → numbers → old code | new code → numbers → scroll`. Код має читатися зліва направо. Зберегти логічну відповідність прокрутки, пошук, folds, навігацію та відкат блоків. Основні файли: `src/ui/DiffEditor.*`, `src/ui/SideBySideDiff.cpp`.
3. Вирівнювання меж панелей користувач **скасував**. Не змінювати їх за скриншотом 170245: там місце для номерів рядків.

Ці UI-правки ще не починалися: були лише перегляд референсів і читання коду. Не вважати попередній прогноз «5–10 хвилин» підтвердженням готовності. Після змін достатні цільова перевірка source/scroll/folds і перегляд заповнених Main/History; не повторювати весь набір заради косметики.

Можлива окрема оптимізація пакування, ще не реалізована: `scripts/package-ubuntu.sh` виконує default build. Перевірено, що target `gittyup` залежить від `gittyup-indexer` та `gittyup-relauncher`; збірка цього target могла б уникнути зайвого збирання тестів. Фактичний target — `gittyup`, `git-manager` є лише OUTPUT_NAME.

Подальший функціональний залишок: групування/пошук репозиторіїв, усі stash у дереві, staging блоків із центру side-by-side, overview, синхронізація прокрутки three-way Index Editor, видалення index entry, розширені операції з історією. Повний перелік — у parity-документі; не звужувати загальну ціль до цих двох UI-штрихів.

## Постійні обмеження

- Спілкування українською. Не пушити без нової вказівки; upstream не додавати як push remote.
- Git-записи перевіряти на тимчасових репозиторіях. Цей checkout дозволений як read-only fixture для профілювання навігації.
- Discover виключений. Наповнення локалізації поза ціллю; розширюваний реєстр en/uk зберегти.
- Уникати Python без потреби. Тести — цільові для зміненої поведінки, Git-записів і ризику втрати даних.
- Перед роботою читати AGENTS.md та skill `git-manager-dev`. Зелений тест або готовий пакет не замінюють схвалення користувача.

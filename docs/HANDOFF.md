# Хендоф — 2026-10-22

Користувач відновив ціль після релізу Alpha 1. Загальна ціль активна й не завершена: користувач ще має особисто перевірити та схвалити реалізацію.

Початкова **Alpha 1** (`0.2.0-alpha.1`, Ubuntu `0.2.0~alpha.1`) зафіксована в `e242cae0`, дзеркальні scrollbars/номери та ширина назви diff — у `db56f9cc` (revision 1). Поточний завершений етап — **Ubuntu revision 2**, `0.2.0~alpha.1-2`. Нові репорти вести в [BACKLOG.md](BACKLOG.md), не перериваючи поточний етап; користувач дозволив делегування, збірки координуються централізовано.

## Зафіксований стан

- Гілка: `feature/smartgit-workspace`. Index Editor і metadata refresh зафіксовані в `63621f81` — `feat: add independent index editing and refresh external Git changes`.
- Revision 2: усі stash newest-first, preview/Apply/Pop/Drop за OID із безпечним підтвердженням Drop; selection переживає refresh/Main↔History. Local використовує реальні selected-file дії, Options перенесено в Edit, верхній Tools прибрано. Persistent branch expander прихований/вимкнений.
- Виправлено хибне накладання довгих diff blocks: native geometry запитується для обох кінців span, кольори replacement/surplus узгоджені з текстом. Нові регресії самодостатні, тимчасові absolute fixtures прибрані.
- Compact Mode у ПКМ toolbar використовує наявний persisted textBelowIcons. Detected tools активуються Use for Diff/Merge; custom commands збережені в Advanced. Безумовний credentials modal прибрано.
- Launcher shortcut: default `gm`, один рядок у General, лише Apply встановлює та зберігає; сторонні файли не перезаписуються. Окремої Terminal/Command Line вкладки немає; legacy page index перенаправлено в General. Plugins лишається на своєму місці за вказівкою користувача.
- Попередні завершені етапи: єдине дерево branches/remotes/tags із наскрізним фільтром (`ca0dcc19`); компактний diff без штучних порожніх рядків і захищений відкат окремого блока working tree (`7d8adbfd`).
- Index Editor уже реалізований, а не відкладений: вибрати файл → **Repository → Index Editor…**. HEAD read-only, Index і Working Tree редагуються та зберігаються незалежно; є перенесення блоків/рядків, Undo, захист від зовнішніх змін. Вхід також через контекстне меню файла або конфігуровану команду toolbar.
- Виправлено застарілі `M` після зовнішнього коміту: окремий watcher Git metadata, підтримка linked worktrees, збереження clean Working Tree row без автоматичного вибору історичного коміту.
- Згадка про повну генерацію Codex міститься в README; AI-generated коментарі прибрані з коду. AI-позначок у повідомлення комітів не додавати.
- Поточна реалізація й обмеження описані в [SMARTGIT-PARITY.md](SMARTGIT-PARITY.md), технічні деталі — у [DEVELOPMENT.md](DEVELOPMENT.md).

## Пакет для користувача

Останній готовий пакет: [**Git Manager Alpha 1, revision 2** — `git-manager_0.2.0~alpha.1-2_amd64.deb`](../build/packages/git-manager_0.2.0~alpha.1-2_amd64.deb), Ubuntu 26.04 amd64. Містить desktop launcher та git-flow-next 2.1.0. Після встановлення повністю перезапустити застосунок.

SHA-256: `a70aaf0c616ecb8f9b8d656ba7fbf9517e132d1c13dace7fb7123f58e80eda11`.

Артефакти `build/` і локальні журнали не зберігаються в Git. `.16` не створювався: після `.15` користувач замовив Alpha 1.

## Перевірки Alpha 1 revision 2

- Збірка app/helpers/змінених test targets пройшла: `/tmp/git-manager-delivery-build.log`. SideBySideDiff — 29 pass, SettingsDialog — 7 pass, цільовий Workspace — 8 pass, ExternalToolsDialog — 5 pass. Журнали `/tmp/git-manager-delivery-{diff,settings,workspace,external}.log`.
- Перевірені реальні temp-repo stash mutations, зміна нумерації під час підтвердження, missing/cancel, вибір старішого stash, Local stage/unstage без зміни сусіднього staging, branch header, Main/History та toolbar persistence. Shortcut Apply перевірено на temp symlink без системного встановлення; draft/сторонній файл не змінюються. External tool argv перевірено на dummy executable.
- Скриншоти `build/verification/stage-final/`: Main/History зі stash, local-menu, settings-credentials, External Tools і точний overlay-source-177 переглянуті. Повний набір CTest не повторювався.
- Пакет перевірено launcher/runtime/licenses/Flow та справжнім чотирисекундним запуском. Apt simulation успішно оновила встановлену revision 1 до revision 2. Журнали `/tmp/git-manager-alpha1-revision2-{package,verification}.log`. Безпосередньо в `.deb` перевірено default alias `gm` у terminal.lua.
- Відтворення: `bash scripts/dev.sh package '0.2.0~alpha.1-2'`. Жодного push не виконувалося. Загальна ціль лишається активною до особистого схвалення користувачем.

## Перевірки Alpha 1 revision 1 (історія)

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

Подальший функціональний залишок: групування/пошук репозиторіїв, вибірковий stash/rename stash, staging блоків із центру side-by-side, overview, синхронізація прокрутки three-way Index Editor, видалення index entry, Local rename/line endings/reset/Undo Last Commit та розширені операції з історією. Повний перелік — у parity-документі; не звужувати загальну ціль до завершеного етапу.

## Постійні обмеження

- Спілкування українською. Не пушити без нової вказівки; upstream не додавати як push remote.
- Git-записи перевіряти на тимчасових репозиторіях. Цей checkout дозволений як read-only fixture для профілювання навігації.
- Discover виключений. Наповнення локалізації поза ціллю; розширюваний реєстр en/uk зберегти.
- Уникати Python без потреби. Тести — цільові для зміненої поведінки, Git-записів і ризику втрати даних.
- Перед роботою читати AGENTS.md та skill `git-manager-dev`. Зелений тест або готовий пакет не замінюють схвалення користувача.
